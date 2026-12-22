#!/usr/bin/env python3
# =============================================================================
# HYDRA-UMC - tools/ui_link_spi.py
# Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
# GPL-3.0-or-later - see LICENSE
# =============================================================================
"""Reference of the cable between one exchange of the display with the Jetson (`tools/ui_link.py`) and SPI3 of the H757 board, with a simulator of the host that can be made to fail.

The Python twin of `src/ui_h757/core/ui_link_spi.c`. Every exchange is two SPI transactions with the READY line of the host between them (the shape of the boot exchange,
`tools/spi_boot_master.py`): the request goes out in the first, the host raises READY when its answer is ready, and the second clocks a window of WINDOW idle bytes in which the
answer starts at the first byte. A damaged frame, an answer to another request, a window without a frame and a failed transaction are tried again up to `max_attempts`; a READY
that never rises ends the exchange at once. The line is shared with the host link of the gateway, so the exchange asks for it first.

`SimHost` is the Jetson side as a double over `ui_link.FakeJetson`; its faults are a plan of fixed numbers or a seeded random one, so a run is deterministic. `AdapterHost` plugs the
adapter in where `ui_link.LinkMaster` expects a host. The cable is DEFINED IN THE SIMULATOR (docs/UI_LINK_SPI.md): the READY pin, the speed and the Jetson endpoint are not known.
Evidence: simulator; nothing here has run on a board or on a Jetson."""
from __future__ import annotations

import configparser
import random
import zlib
from dataclasses import dataclass, field
from pathlib import Path

import spi_boot_master as boot
import ui_link as link

ROOT = Path(__file__).resolve().parents[1]
CONFIG_PATH = ROOT / "config" / "ui_link_spi.cfg"
WINDOW = boot.FRAME_OVERHEAD + boot.MAX_PAYLOAD  # the longest frame of the link: 270 bytes
IDLE = 0xFF

LIMITS = {"max_attempts": (1, 10), "ready_timeout_polls": (1, 100000), "ready_poll_ms": (0, 100), "answer_wait_ms": (0, 1000)}


class ConfigError(ValueError):
    """A set of numbers that cannot work."""


@dataclass(frozen=True)
class Config:
    ready_known: bool = False
    max_attempts: int = 3
    ready_timeout_polls: int = 200
    ready_poll_ms: int = 1
    answer_wait_ms: int = 5

    def __post_init__(self) -> None:
        for name, (low, high) in LIMITS.items():
            value = getattr(self, name)
            if not isinstance(value, int) or isinstance(value, bool) or not low <= value <= high:
                raise ConfigError(f"{name} must be a whole number from {low} to {high}")


def load_config(path: Path = CONFIG_PATH) -> Config:
    parser = configparser.ConfigParser()
    if not parser.read(path, encoding="utf-8"):
        raise ConfigError(f"{path} cannot be read")
    section = parser["link"]
    known = section.getint("ready_known")
    if known not in (0, 1):
        raise ConfigError("ready_known must be 0 or 1")
    return Config(
        ready_known=bool(known),
        max_attempts=section.getint("max_attempts"),
        ready_timeout_polls=section.getint("ready_timeout_polls"),
        ready_poll_ms=section.getint("ready_poll_ms"),
        answer_wait_ms=section.getint("answer_wait_ms"),
    )


def answer_length(window: bytes) -> int:
    """The length of the frame that starts the window, or 0 when it does not start with one."""
    return boot.answer_length(window)


def check_frame(frame: bytes) -> int | None:
    """The sequence of a whole frame whose CRC and shape are right, or None. There is no filter on the type (ui_link_decode_frame): the master of the exchange judges it."""
    if len(frame) < boot.FRAME_OVERHEAD or frame[0] != boot.SYNC:
        return None
    declared = int.from_bytes(frame[4:6], "little")
    if declared > boot.MAX_PAYLOAD or len(frame) != boot.FRAME_OVERHEAD + declared:
        return None
    if int.from_bytes(frame[-4:], "little") != zlib.crc32(frame[:-4]):
        return None
    return int.from_bytes(frame[2:4], "little")


@dataclass
class Counters:
    exchanges: int = 0
    transactions: int = 0
    answered: int = 0
    retries: int = 0
    line_busy: int = 0
    ready_timeouts: int = 0
    spi_failures: int = 0
    no_frame: int = 0
    bad_crc: int = 0
    wrong_sequence: int = 0
    gave_up: int = 0


class Line:
    """What the adapter needs of the board: the operations of ui_link_spi_ops_t. A double subclasses it."""

    def acquire(self) -> bool:
        raise NotImplementedError

    def release(self) -> None:
        raise NotImplementedError

    def send(self, frame: bytes) -> bool:
        raise NotImplementedError

    def receive(self, length: int) -> bytes | None:
        raise NotImplementedError

    def ready(self) -> bool:
        raise NotImplementedError

    def pause_ms(self, ms: int) -> None:
        raise NotImplementedError


class UiLinkSpi:
    """The adapter: `transact` is what `ui_link_transact_t` is."""

    def __init__(self, line: Line, config: Config | None = None) -> None:
        self.line = line
        self.config = config or Config()
        self.counters = Counters()

    def _wait_for_answer(self) -> bool:
        if not self.config.ready_known:
            self.line.pause_ms(self.config.answer_wait_ms)
            return True
        polls = 0
        while not self.line.ready():
            polls += 1
            if polls >= self.config.ready_timeout_polls:
                return False
            self.line.pause_ms(self.config.ready_poll_ms)
        return True

    def transact(self, request: bytes, now_ms: int = 0) -> bytes | None:
        """One request, its answer. None when no whole right answer came back."""
        if not boot.FRAME_OVERHEAD <= len(request) <= WINDOW:
            return None
        wanted = int.from_bytes(request[2:4], "little")
        c = self.counters
        if not self.line.acquire():
            c.line_busy += 1
            return None
        c.exchanges += 1
        result: bytes | None = None
        try:
            for attempt in range(self.config.max_attempts):
                if attempt:
                    c.retries += 1
                c.transactions += 1
                if not self.line.send(request):
                    c.spi_failures += 1
                    continue
                if not self._wait_for_answer():
                    c.ready_timeouts += 1
                    break
                c.transactions += 1
                window = self.line.receive(WINDOW)
                if window is None:
                    c.spi_failures += 1
                    continue
                length = answer_length(window)
                if length == 0:
                    c.no_frame += 1
                    continue
                frame = bytes(window[:length])
                sequence = check_frame(frame)
                if sequence is None:
                    c.bad_crc += 1
                    continue
                if sequence != wanted:
                    c.wrong_sequence += 1
                    continue
                result = frame
                break
        finally:
            self.line.release()
        if result is None:
            c.gave_up += 1
        else:
            c.answered += 1
        return result


@dataclass
class FaultPlan:
    """What goes wrong on the simulated host, by count of exchange answers (1-based) or by chance from a seed.

    `*_on`: sets of answer numbers; `ready_late_polls`: polls of READY that read low before it rises, for the answers in `late_on`; `fail_send_on` / `fail_receive_on`: transactions the
    peripheral refuses, counted per transaction of that kind. With `seed` set, every answer is also lost, damaged or late with the given probabilities, always in the same way for the
    same seed."""

    lose_on: set[int] = field(default_factory=set)         # the window comes back idle: READY rose but no frame
    corrupt_on: set[int] = field(default_factory=set)      # one byte of the frame is flipped (bad CRC)
    truncate_on: set[int] = field(default_factory=set)     # the length field says more than the window holds
    wrong_sequence_on: set[int] = field(default_factory=set)
    late_on: set[int] = field(default_factory=set)
    ready_late_polls: int = 3
    never_ready_on: set[int] = field(default_factory=set)
    fail_send_on: set[int] = field(default_factory=set)
    fail_receive_on: set[int] = field(default_factory=set)
    busy_on: set[int] = field(default_factory=set)         # acquisitions of the line that are refused (1-based)
    seed: int | None = None
    p_lose: float = 0.0
    p_corrupt: float = 0.0
    p_late: float = 0.0


class SimHost(Line):
    """The Jetson side and the wire, as a double: a `FakeJetson` behind the two transactions and the READY line, with the faults of a `FaultPlan`."""

    def __init__(self, jetson: link.FakeJetson, plan: FaultPlan | None = None) -> None:
        self.jetson = jetson
        self.plan = plan or FaultPlan()
        self.rng = random.Random(self.plan.seed if self.plan.seed is not None else 0)
        self.clock_ms = 0
        self.answers = 0
        self.sends = 0
        self.receives = 0
        self.acquisitions = 0
        self.holding = False
        self.history: list[str] = []
        self._staged = b""
        self._polls = 0
        self._late_polls = 0
        self._never_ready = False

    def now_ms(self) -> int:
        return self.clock_ms

    # the operations of the line
    def acquire(self) -> bool:
        self.acquisitions += 1
        if self.acquisitions in self.plan.busy_on or self.holding:
            self.history.append("busy")
            return False
        self.holding = True
        self.history.append("acquire")
        return True

    def release(self) -> None:
        self.holding = False
        self.history.append("release")

    def send(self, frame: bytes) -> bool:
        self.sends += 1
        self.history.append("send")
        if self.sends in self.plan.fail_send_on:
            return False
        self.answers += 1
        n = self.answers
        plan = self.plan
        answer = self.jetson.answer(frame, self.clock_ms)
        random_roll = (self.rng.random(), self.rng.random(), self.rng.random()) if plan.seed is not None else (1.0, 1.0, 1.0)
        window = bytearray(IDLE for _ in range(WINDOW))
        if answer is not None and n not in plan.lose_on and random_roll[0] >= plan.p_lose:
            data = bytearray(answer)
            if n in plan.wrong_sequence_on:
                data[2:4] = ((int.from_bytes(data[2:4], "little") + 1) & 0xFFFF).to_bytes(2, "little")
                data[-4:] = zlib.crc32(bytes(data[:-4])).to_bytes(4, "little")
            if n in plan.corrupt_on or random_roll[1] < plan.p_corrupt:
                data[min(8, len(data) - 1)] ^= 0x40
            if n in plan.truncate_on:
                data[4:6] = (boot.MAX_PAYLOAD + 40).to_bytes(2, "little")
            window[: len(data)] = data
        self._staged = bytes(window)
        self._polls = 0
        self._never_ready = n in plan.never_ready_on
        self._late_polls = plan.ready_late_polls if (n in plan.late_on or random_roll[2] < plan.p_late) else 0
        return True

    def ready(self) -> bool:
        self.history.append("ready")
        if self._never_ready:
            self._polls += 1
            return False
        if self._polls >= self._late_polls:
            return True
        self._polls += 1
        return False

    def pause_ms(self, ms: int) -> None:
        self.clock_ms += ms

    def receive(self, length: int) -> bytes | None:
        self.receives += 1
        self.history.append("receive")
        if self.receives in self.plan.fail_receive_on:
            return None
        window, self._staged = self._staged, bytes([IDLE]) * WINDOW
        return window[:length]


class AdapterHost:
    """Where `ui_link.LinkMaster` expects a host (`answer(request, now_ms)`): the exchange goes through the adapter and the simulated wire."""

    def __init__(self, adapter: UiLinkSpi) -> None:
        self.adapter = adapter

    def answer(self, request: bytes, now_ms: int) -> bytes | None:
        return self.adapter.transact(request, now_ms)


def build(jetson: link.FakeJetson, plan: FaultPlan | None = None, config: Config | None = None) -> tuple[UiLinkSpi, SimHost]:
    host = SimHost(jetson, plan)
    return UiLinkSpi(host, config), host
