#!/usr/bin/env python3
# =============================================================================
# HYDRA-UMC - tools/ui_pin_order.py
# Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
# GPL-3.0-or-later - see LICENSE
# =============================================================================
"""The order that resets the operator PIN of the display, over the link of the Jetson (`src/ui_h757/spec/jetson_link.json`, `docs/OPERATOR_PIN_ORDER.md`).

Two sides, both driven by the time a caller passes in:

* `PinOrderMaster` is the H757: while the order is switched on (`config/pin_order.cfg`, off as it ships) it asks the Jetson every `poll_period_ms` whether an order waits, checks
  the order ITSELF (a MAC with a key it shares only with the server, a counter above the greatest one it ever obeyed, kept across restarts) and only then erases the PIN store.
  The counter is saved BEFORE the PIN is erased: a power cut between the two leaves the PIN and spends the order, and the server has to issue another. A display that is off, holds
  no key, cannot read its counter or cannot save it never erases anything. The result goes back to the Jetson, which answers with nothing.
* `PinOrderRelay` is the Jetson: it holds NO key and only carries what the server left in the spool folder (`order.json`), never an order whose counter the master already
  obeyed, and writes the result the master reports (`result.json`). A file that is not exactly what the server writes is not carried.

The bytes and the rule are those of `hydra_umc_sdk.operator_pin_order` (the same twelve cases are replayed in tests/test_ui_pin_order.py). Evidence: simulator; nothing here ran
on a Jetson or a board."""
from __future__ import annotations

import configparser
import hashlib
import hmac
import json
import os
import struct
import sys
from collections.abc import Callable
from dataclasses import dataclass
from datetime import UTC, datetime
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import spi_boot_master as boot  # noqa: E402
import ui_link as link  # noqa: E402
import ui_pin  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
CONFIG_PATH = ROOT / "config" / "pin_order.cfg"
SPEC = link.CONFIG["pin_order"]
TAG = SPEC["tag"].encode("ascii")
KEY_BYTES, MAC_BYTES, OP_RESET = SPEC["key_bytes"], SPEC["mac_bytes"], SPEC["op_reset"]
RESULTS = {int(code): name for code, name in SPEC["results"].items()}
APPLIED, BAD_MAC, REPLAY, WRITE_FAILED, DISABLED, BAD_ORDER = 0, 1, 2, 3, 4, 5
COUNTER_MAX = 0xFFFFFFFF
T_REQ, T_RESULT = link.FRAMES["PIN_ORDER_REQ"]["type"], link.FRAMES["PIN_ORDER_RESULT"]["type"]
T_ORDER, T_NONE = link.FRAMES["PIN_ORDER"]["type"], link.FRAMES["PIN_ORDER_NONE"]["type"]
MASTER_TYPES, HOST_TYPES = {T_REQ, T_RESULT}, {T_ORDER, T_NONE}
REQ_FORMAT, RESULT_FORMAT, ORDER_FORMAT = "<I", "<IB", "<BI32s"
RESULT_ATTEMPTS = 3
MAX_SPOOL_BYTES = 512


class ConfigError(ValueError):
    pass


def load_settings(path: Path = CONFIG_PATH) -> dict[str, int]:
    parser = configparser.ConfigParser(interpolation=None)
    if not parser.read(path, encoding="utf-8"):
        raise ConfigError(f"cannot read {path}")
    try:
        values = {"enabled": parser.getint("pin_order", "enabled"), "poll_period_ms": parser.getint("pin_order", "poll_period_ms"),
                  "result_attempts": parser.getint("pin_order", "result_attempts")}
    except (configparser.Error, ValueError) as error:
        raise ConfigError(str(error)) from error
    if values["enabled"] not in (0, 1) or not 100 <= values["poll_period_ms"] <= 60000 or not 1 <= values["result_attempts"] <= 5:
        raise ConfigError("the [pin_order] values of config/pin_order.cfg are out of range")
    return values


def order_mac(key: bytes, op: int, counter: int) -> bytes:
    if len(key) != KEY_BYTES:
        raise ValueError("the key of the order is %d bytes" % KEY_BYTES)
    return hmac.new(key, TAG + struct.pack("<BI", op, counter), hashlib.sha256).digest()


def encode_order(key: bytes, op: int, counter: int, sequence: int) -> bytes:
    return boot.encode(T_ORDER, sequence, struct.pack(ORDER_FORMAT, op, counter, order_mac(key, op, counter)))


def check_order(key: bytes | None, enabled: bool, last_counter: int, op: int, counter: int, mac: bytes) -> int:
    """The result code. The order of the checks is part of the rule: off or keyless says `disabled` before anything else."""
    if not enabled or key is None or len(key) != KEY_BYTES:
        return DISABLED
    if op != OP_RESET or not 1 <= counter <= COUNTER_MAX:
        return BAD_ORDER
    if not hmac.compare_digest(order_mac(key, op, counter), mac):
        return BAD_MAC
    if counter <= last_counter:
        return REPLAY
    return APPLIED


class CounterCell:
    """The greatest counter the display ever obeyed, as the non-volatile cell that keeps it; `fail_load` and `fail_save` make it fail, to test the refusals."""

    def __init__(self, value: int = 0) -> None:
        self.value, self.fail_load, self.fail_save = value, False, False

    def load(self) -> int | None:
        return None if self.fail_load else self.value

    def save(self, value: int) -> bool:
        if self.fail_save:
            return False
        self.value = value
        return True


@dataclass
class PinOrderMaster:
    transact: Callable[[bytes, int], bytes | None]
    store: ui_pin.PinStore
    key: bytes | None
    counter: CounterCell
    enabled: bool = False
    period_ms: int = 1000
    attempts: int = RESULT_ATTEMPTS
    sequence: int = 0
    last_poll: int = -(10**9)
    last_counter: int | None = None
    applied: int = 0
    refused: int = 0
    last_result: int | None = None
    transactions: int = 0

    def _ask(self, kind: int, payload: bytes, now_ms: int) -> tuple[int, bytes] | None:
        self.sequence = (self.sequence + 1) & 0xFFFF
        self.transactions += 1
        answer = self.transact(boot.encode(kind, self.sequence, payload), now_ms)
        if answer is None:
            return None
        try:
            kind, sequence, body = boot.decode(answer, HOST_TYPES)
        except boot.FrameError:
            return None
        return (kind, body) if sequence == self.sequence else None  # an answer for another request is never believed

    def _decide(self, op: int, counter: int, mac: bytes) -> int:
        known = self.counter.load()
        if self.enabled and self.key is not None and known is None:
            return WRITE_FAILED  # the greatest counter cannot be read: nothing is obeyed
        self.last_counter = known
        result = check_order(self.key, self.enabled, known or 0, op, counter, mac)
        if result != APPLIED:
            return result
        if not self.counter.save(counter):
            return WRITE_FAILED  # the order is not spent, so the PIN stays
        try:
            self.store.erase()
        except Exception:  # a cut of the power or a failed write: the PIN may be half there, the order is spent
            return WRITE_FAILED
        self.last_counter = counter
        return APPLIED

    def step(self, now_ms: int) -> int | None:
        """Runs what is due. The result of an order that arrived, else None. Nothing at all goes on the link while the order is off."""
        if not self.enabled or now_ms - self.last_poll < self.period_ms:
            return None
        self.last_poll = now_ms
        known = self.counter.load()
        answer = self._ask(T_REQ, struct.pack(REQ_FORMAT, known or 0), now_ms)
        if answer is None or answer[0] != T_ORDER or len(answer[1]) != struct.calcsize(ORDER_FORMAT):
            return None
        op, counter, mac = struct.unpack(ORDER_FORMAT, answer[1])
        result = self._decide(op, counter, mac)
        self.last_result = result
        if result == APPLIED:
            self.applied += 1
        else:
            self.refused += 1
        for _ in range(self.attempts):
            if self._ask(T_RESULT, struct.pack(RESULT_FORMAT, counter, result), now_ms) is not None:
                break
        return result


def _read_spool(path: Path) -> dict | None:
    try:
        info = path.lstat()
        if not path.is_file() or path.is_symlink() or info.st_size > MAX_SPOOL_BYTES:
            return None
        document = json.loads(path.read_bytes())
    except (OSError, ValueError):
        return None
    return document if isinstance(document, dict) else None


class PinOrderRelay:
    """The Jetson side. It carries bytes; it cannot make an order, because it has no key."""

    def __init__(self, spool: Path, clock: Callable[[], datetime] | None = None) -> None:
        self.spool, self.clock = spool, clock or (lambda: datetime.now(UTC))
        self.carried = 0

    def _order(self, last_counter: int) -> tuple[int, int, bytes] | None:
        document = _read_spool(self.spool / "order.json")
        if document is None or set(document) != {"op", "counter", "mac"}:
            return None
        op, counter, mac_hex = document["op"], document["counter"], document["mac"]
        if op != OP_RESET or not isinstance(counter, int) or isinstance(counter, bool) or not 1 <= counter <= COUNTER_MAX or counter <= last_counter:
            return None
        if not isinstance(mac_hex, str) or len(mac_hex) != 2 * MAC_BYTES:
            return None
        try:
            return op, counter, bytes.fromhex(mac_hex)
        except ValueError:
            return None

    def _write_result(self, counter: int, result: int) -> None:
        document = {"counter": counter, "result": RESULTS[result], "at": self.clock().strftime("%Y-%m-%dT%H:%M:%SZ")}
        target = self.spool / "result.json"
        temporary = self.spool / "result.json.tmp"
        temporary.write_text(json.dumps(document), encoding="utf-8")
        os.replace(temporary, target)
        pending = _read_spool(self.spool / "order.json")
        if pending is not None and isinstance(pending.get("counter"), int) and pending["counter"] <= counter:
            try:
                (self.spool / "order.json").unlink()
            except OSError:
                pass

    def answer(self, kind: int, sequence: int, payload: bytes) -> bytes | None:
        """The answer to a PIN request of the master, or None when it cannot be trusted (a payload of the wrong size is not answered)."""
        if kind == T_REQ and len(payload) == struct.calcsize(REQ_FORMAT):
            order = self._order(struct.unpack(REQ_FORMAT, payload)[0])
            if order is None:
                return boot.encode(T_NONE, sequence)
            self.carried += 1
            return boot.encode(T_ORDER, sequence, struct.pack(ORDER_FORMAT, *order))
        if kind == T_RESULT and len(payload) == struct.calcsize(RESULT_FORMAT):
            counter, result = struct.unpack(RESULT_FORMAT, payload)
            if result not in RESULTS:
                return None
            try:
                self._write_result(counter, result)
            except OSError:
                return None
            return boot.encode(T_NONE, sequence)
        return None


# ---------------------------------------------------------------- the vectors of the C twin
VECTORS_JSON = ROOT / "tests" / "operator_pin_order_vectors.json"
VECTORS_HEADER = ROOT / "src" / "ui_h757" / "test" / "ui_pin_order_vectors.h"


def _bytes_c(data: bytes) -> str:
    return ", ".join(f"0x{byte:02x}" for byte in data)


def render_vectors_header() -> str:
    """The text of src/ui_h757/test/ui_pin_order_vectors.h: the cases of the shared vectors (tests/operator_pin_order_vectors.json, a copy of the one of the SDK) as C data."""
    document = json.loads(VECTORS_JSON.read_text(encoding="utf-8"))
    lines = [
        "/* =============================================================================",
        " * HYDRA-UMC Firmware - src/ui_h757/test/ui_pin_order_vectors.h",
        " * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>",
        " * GPL-3.0-or-later - see LICENSE",
        " * ============================================================================= */",
        "/* Written by tools/ui_pin_order.py (--write-vectors) from tests/operator_pin_order_vectors.json. Do not edit: change the data and run the tool. */",
        "#ifndef UI_PIN_ORDER_VECTORS_H",
        "#define UI_PIN_ORDER_VECTORS_H",
        "",
        "#include <stdint.h>",
        "",
        "typedef struct { uint8_t enabled; uint8_t has_key; uint32_t last; uint8_t op; uint32_t counter; uint8_t mac[32]; uint8_t expect; } ui_vec_pin_order_case_t;",
        "",
        f"static const uint8_t ui_vec_pin_order_key[32] = {{{_bytes_c(bytes.fromhex(document['key']))}}};",
    ]
    for counter, mac in document["macs"].items():
        lines.append(f"static const uint8_t ui_vec_pin_order_mac_{counter}[32] = {{{_bytes_c(bytes.fromhex(mac))}}};")
    lines += ["", "static const ui_vec_pin_order_case_t ui_vec_pin_order_cases[] = {"]
    for case in document["cases"]:
        mac = bytes.fromhex(case["mac"])
        lines.append(f"    /* {case['name']} */ {{{int(case['enabled'])}, {int(case['has_key'])}, {case['last_counter']}u, {case['op']}, {case['counter']}u, {{{_bytes_c(mac)}}}, {case['result']}}},")
    lines += ["};", f"#define UI_VEC_PIN_ORDER_CASES {len(document['cases'])}u", "", "#endif /* UI_PIN_ORDER_VECTORS_H */", ""]
    return "\n".join(lines)


def main(argv: list[str]) -> int:
    if argv == ["--write-vectors"]:
        VECTORS_HEADER.write_text(render_vectors_header(), encoding="utf-8", newline="\n")
        print("wrote", VECTORS_HEADER)
        return 0
    if argv == ["--check"]:
        same = VECTORS_HEADER.read_text(encoding="utf-8") == render_vectors_header()
        print("ui_pin_order vectors:", "PASS" if same else "FAIL (run --write-vectors)")
        return 0 if same else 1
    print("usage: ui_pin_order.py --write-vectors | --check", file=sys.stderr)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
