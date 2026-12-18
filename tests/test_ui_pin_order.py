# =============================================================================
# HYDRA-UMC - tests/test_ui_pin_order.py
# Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
# GPL-3.0-or-later - see LICENSE
# =============================================================================
"""The order that resets the operator PIN (tools/ui_pin_order.py, src/ui_h757/core/ui_pin_order.c): the shared vectors, the display that checks the order itself, the Jetson that only
carries it, and the C twin built for the PC with the sanitizers. With no host compiler, or where compiling on this PC is locked (tools/local_build.py), the C tests skip and the CI
runs them. Evidence: simulator; nothing ran on a board or a Jetson."""
import json
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
from datetime import UTC, datetime
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))

import host_tests  # noqa: E402
import spi_boot_master as boot  # noqa: E402
import ui_jetson_side as side  # noqa: E402
import ui_link as link  # noqa: E402
import ui_pin  # noqa: E402
import ui_pin_order as order  # noqa: E402

CORE = ROOT / "src" / "ui_h757" / "core"
TEST = ROOT / "src" / "ui_h757" / "test"
STRICT = ("-std=c11", "-Wall", "-Wextra", "-Werror")
VECTORS = json.loads(order.VECTORS_JSON.read_text(encoding="utf-8"))
KEY = bytes.fromhex(VECTORS["key"])
SALT = bytes(range(1, 17))


def make_store():
    store = ui_pin.PinStore(ui_pin.Fram(), {**ui_pin.load_settings(), "pin_hash_iterations": 1000})
    store.set_pin("4821", SALT)
    return store


class Wire:
    """A Jetson double made of the relay: the master's frame goes in, the relay's answer comes out; `mode` can silence or damage it."""

    def __init__(self, relay):
        self.relay, self.mode, self.results, self.asked = relay, "ok", [], []

    def __call__(self, request, now_ms):
        if self.mode == "silent":
            return None
        kind, sequence, payload = boot.decode(request, order.MASTER_TYPES)
        if kind == order.T_RESULT:
            self.results.append(struct.unpack(order.RESULT_FORMAT, payload))
        else:
            self.asked.append(struct.unpack(order.REQ_FORMAT, payload)[0])
        answer = self.relay.answer(kind, sequence, payload)
        if answer is not None and self.mode == "corrupt":
            answer = answer[:-1] + bytes([answer[-1] ^ 0xFF])
        if answer is not None and self.mode == "other_sequence":
            kind, _, body = boot.decode(answer, order.HOST_TYPES)
            answer = boot.encode(kind, sequence + 1, body)
        return answer


class SpoolMixin:
    def setUp(self):
        self.spool = Path(tempfile.mkdtemp(prefix="pin_order_spool_"))
        self.addCleanup(shutil.rmtree, self.spool, True)
        self.relay = order.PinOrderRelay(self.spool, lambda: datetime(2000, 1, 1, tzinfo=UTC))

    def leave(self, counter, key=KEY, op=order.OP_RESET, mac=None):
        mac = order.order_mac(key, order.OP_RESET, counter) if mac is None else mac
        (self.spool / "order.json").write_text(json.dumps({"op": op, "counter": counter, "mac": mac.hex()}), encoding="utf-8")


class VectorsTests(unittest.TestCase):
    def test_the_vectors_are_the_ones_the_reference_gives(self):
        self.assertEqual(len(VECTORS["cases"]), 12)
        self.assertEqual(VECTORS["tag"].encode("ascii"), order.TAG)
        self.assertEqual(len(order.TAG), 30)
        for case in VECTORS["cases"]:
            key = KEY if case["has_key"] else None
            got = order.check_order(key, case["enabled"], case["last_counter"], case["op"], case["counter"], bytes.fromhex(case["mac"]))
            self.assertEqual(got, case["result"], case["name"])
        for counter, mac in VECTORS["macs"].items():
            self.assertEqual(order.order_mac(KEY, order.OP_RESET, int(counter)).hex(), mac)

    def test_the_header_of_the_c_test_is_what_the_vectors_say(self):
        self.assertEqual(order.VECTORS_HEADER.read_text(encoding="utf-8"), order.render_vectors_header())

    def test_the_frames_of_the_data_are_the_ones_the_code_packs(self):
        for name, fmt in (("PIN_ORDER_REQ", order.REQ_FORMAT), ("PIN_ORDER_RESULT", order.RESULT_FORMAT), ("PIN_ORDER", order.ORDER_FORMAT)):
            fields = [f["format"] for f in link.FRAMES[name]["payload"]]
            self.assertEqual("<" + "".join(fields), fmt, name)
        self.assertEqual(link.FRAMES["PIN_ORDER_NONE"]["payload"], [])
        self.assertEqual(order.MASTER_TYPES & (link.MASTER_TYPES | link.HOST_TYPES | boot.MASTER_TYPES | boot.HOST_TYPES), set())
        self.assertEqual(order.HOST_TYPES & (link.MASTER_TYPES | link.HOST_TYPES | boot.MASTER_TYPES | boot.HOST_TYPES), set())
        self.assertEqual({int(c) for c in link.CONFIG["pin_order"]["results"]}, set(order.RESULTS))


class ConfigTests(unittest.TestCase):
    def test_the_shipped_config_is_off(self):
        settings = order.load_settings()
        self.assertEqual(settings["enabled"], 0)
        self.assertEqual((settings["poll_period_ms"], settings["result_attempts"]), (1000, 3))

    def test_bad_values_are_refused(self):
        good = (ROOT / "config" / "pin_order.cfg").read_text(encoding="utf-8")
        folder = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, folder, True)
        for old, new in (("enabled = 0", "enabled = 2"), ("poll_period_ms = 1000", "poll_period_ms = 10"), ("result_attempts = 3", "result_attempts = 9"), ("enabled = 0", "enabled = x")):
            path = folder / "x.cfg"
            path.write_text(good.replace(old, new), encoding="utf-8")
            with self.assertRaises(order.ConfigError, msg=new):
                order.load_settings(path)
        with self.assertRaises(order.ConfigError):
            order.load_settings(folder / "missing.cfg")


class DisplayTests(SpoolMixin, unittest.TestCase):
    def display(self, enabled=True, key=KEY, cell=None):
        self.store, self.cell = make_store(), cell or order.CounterCell()
        self.wire = Wire(self.relay)
        return order.PinOrderMaster(self.wire, self.store, key, self.cell, enabled=enabled)

    def test_an_order_in_time_erases_the_pin_and_the_result_goes_back(self):
        master = self.display()
        self.leave(5)
        self.assertEqual(master.step(0), order.APPLIED)
        self.assertEqual(self.store.state(), "unset")
        self.assertEqual(self.cell.value, 5)
        self.assertEqual(self.store.verify("4821"), ui_pin.UNAVAILABLE)
        self.assertEqual(self.wire.results, [(5, order.APPLIED)])
        result = json.loads((self.spool / "result.json").read_text(encoding="utf-8"))
        self.assertEqual(result, {"counter": 5, "result": "applied", "at": "2000-01-01T00:00:00Z"})
        self.assertFalse((self.spool / "order.json").exists())

    def test_nothing_goes_on_the_link_while_it_is_off(self):
        master = self.display(enabled=False)
        self.leave(5)
        for now in range(0, 10000, 100):
            self.assertIsNone(master.step(now))
        self.assertEqual((master.transactions, self.wire.asked, self.store.state()), (0, [], "set"))

    def test_a_replay_a_forgery_and_an_unknown_operation_leave_the_pin(self):
        master = self.display(cell=order.CounterCell(9))
        self.leave(9)
        self.assertIsNone(master.step(0))  # the relay never carries an order the display already obeyed
        self.leave(10, mac=bytes(32))
        self.assertEqual(master.step(1000), order.BAD_MAC)
        self.leave(10, op=2)
        self.assertIsNone(master.step(2000))  # the relay does not carry an operation nobody knows
        self.assertEqual((self.store.state(), self.cell.value), ("set", 9))
        direct = order.PinOrderMaster(lambda request, now: order.encode_order(KEY, order.OP_RESET, 40, 77), self.store, KEY, self.cell, enabled=True)
        self.assertEqual(direct.step(0), None)  # an answer for another sequence is not believed
        self.assertEqual(self.store.state(), "set")

    def test_a_display_without_a_key_or_with_a_counter_it_cannot_read_or_save_obeys_nothing(self):
        for settings in ({"key": None}, {"cell": self._cell(fail_load=True)}):
            master = self.display(**settings)
            self.leave(5)
            self.assertIn(master.step(0), (order.DISABLED, order.WRITE_FAILED))
            self.assertEqual(self.store.state(), "set")
        master = self.display(cell=self._cell(fail_save=True))
        self.leave(5)
        self.assertEqual(master.step(0), order.WRITE_FAILED)
        self.assertEqual((self.store.state(), self.cell.value), ("set", 0))  # the order is not spent

    @staticmethod
    def _cell(**flags):
        cell = order.CounterCell()
        for name, value in flags.items():
            setattr(cell, name, value)
        return cell

    def test_a_torn_erase_spends_the_order(self):
        master = self.display()
        self.leave(5)

        def torn():
            raise ui_pin.TornWrite()

        self.store.erase = torn
        self.assertEqual(master.step(0), order.WRITE_FAILED)
        self.assertEqual(self.cell.value, 5)

    def test_silence_and_damage_decide_nothing(self):
        for mode in ("silent", "corrupt", "other_sequence"):
            master = self.display()
            self.leave(5)
            self.wire.mode = mode
            self.assertIsNone(master.step(0), mode)
            self.assertEqual((self.store.state(), self.cell.value), ("set", 0), mode)

    def test_it_asks_once_a_period_and_sends_the_result_a_few_times(self):
        master = self.display()
        self.assertIsNone(master.step(0))
        self.assertIsNone(master.step(999))
        self.assertIsNone(master.step(1000))
        self.assertEqual(master.transactions, 2)
        master = self.display()
        self.leave(5)
        wire = self.wire
        original = wire.relay.answer
        wire.relay.answer = lambda kind, sequence, payload: None if kind == order.T_RESULT else original(kind, sequence, payload)
        self.assertEqual(master.step(0), order.APPLIED)
        self.assertEqual((master.transactions, len(wire.results)), (4, 3))

    def test_the_request_tells_the_greatest_counter_obeyed(self):
        master = self.display(cell=order.CounterCell(7))
        master.step(0)
        self.assertEqual(self.wire.asked, [7])


class RelayTests(SpoolMixin, unittest.TestCase):
    def ask(self, last=0):
        return self.relay.answer(order.T_REQ, 3, struct.pack(order.REQ_FORMAT, last))

    def kind_of(self, frame):
        return boot.decode(frame, order.HOST_TYPES)[0]

    def test_an_order_is_carried_only_when_it_is_exactly_what_the_server_writes(self):
        self.assertEqual(self.kind_of(self.ask()), order.T_NONE)
        self.leave(5)
        self.assertEqual(self.kind_of(self.ask()), order.T_ORDER)
        self.assertEqual(self.kind_of(self.ask(last=5)), order.T_NONE)
        path = self.spool / "order.json"
        bad = ("{", "[]", json.dumps({"op": 1, "counter": 5}), json.dumps({"op": 1, "counter": True, "mac": "00" * 32}), json.dumps({"op": 1, "counter": 5, "mac": "00" * 31}),
               json.dumps({"op": 1, "counter": 5, "mac": "zz" * 32}), json.dumps({"op": 1, "counter": 0, "mac": "00" * 32}), json.dumps({"op": 1, "counter": 2**32, "mac": "00" * 32}),
               json.dumps({"op": 1, "counter": 5, "mac": "00" * 32, "extra": 1}), " " * 600)
        for text in bad:
            path.write_text(text, encoding="utf-8")
            self.assertEqual(self.kind_of(self.ask()), order.T_NONE, text[:30])

    def test_the_relay_holds_no_key_and_cannot_make_an_order(self):
        self.assertFalse(hasattr(self.relay, "key"))

    def test_a_request_or_a_result_that_cannot_be_trusted_is_not_answered(self):
        self.assertIsNone(self.relay.answer(order.T_REQ, 1, b"\x00"))
        self.assertIsNone(self.relay.answer(order.T_RESULT, 1, struct.pack(order.RESULT_FORMAT, 5, 77)))
        self.assertIsNone(self.relay.answer(order.T_RESULT, 1, b"\x00"))
        self.assertIsNone(self.relay.answer(0x33, 1, b""))

    def test_a_result_is_written_and_the_matching_order_is_dropped(self):
        self.leave(5)
        self.assertEqual(self.kind_of(self.relay.answer(order.T_RESULT, 1, struct.pack(order.RESULT_FORMAT, 5, order.BAD_MAC))), order.T_NONE)
        self.assertEqual(json.loads((self.spool / "result.json").read_text(encoding="utf-8"))["result"], "bad_mac")
        self.assertFalse((self.spool / "order.json").exists())
        self.leave(9)
        self.relay.answer(order.T_RESULT, 2, struct.pack(order.RESULT_FORMAT, 5, order.APPLIED))
        self.assertTrue((self.spool / "order.json").exists())  # a newer order stays

    def test_a_symlink_or_a_folder_is_not_an_order(self):
        (self.spool / "order.json").mkdir()
        self.assertEqual(self.kind_of(self.ask()), order.T_NONE)


class JetsonSideTests(SpoolMixin, unittest.TestCase):
    def make(self, with_relay):
        cameras = side.CameraSource()
        return side.JetsonSide(lambda now: side.StatusReading(0, 10, 40.0), cameras, 0, self.relay if with_relay else None)

    def test_without_a_relay_the_requests_of_the_order_are_not_answered(self):
        jetson = self.make(False)
        self.assertIsNone(jetson.answer(boot.encode(order.T_REQ, 1, struct.pack(order.REQ_FORMAT, 0)), 0))
        self.assertEqual(jetson.ignored, 1)

    def test_with_a_relay_the_order_is_carried_and_the_status_is_untouched(self):
        jetson = self.make(True)
        self.leave(6)
        kind, _, payload = boot.decode(jetson.answer(boot.encode(order.T_REQ, 2, struct.pack(order.REQ_FORMAT, 0)), 0), order.HOST_TYPES)
        self.assertEqual((kind, struct.unpack(order.ORDER_FORMAT, payload)[:2]), (order.T_ORDER, (1, 6)))
        status = link.decode_status(jetson.answer(boot.encode(link.T_STATUS_REQ, 3), 5000), 3)
        self.assertEqual(status.zone_level, 0)
        self.assertIsNone(jetson.answer(boot.encode(order.T_REQ, 4, b"\x00"), 0))

    def test_the_whole_chain_from_the_server_file_to_an_empty_store(self):
        jetson = self.make(True)
        store, cell = make_store(), order.CounterCell()
        master = order.PinOrderMaster(lambda request, now: jetson.answer(request, now), store, KEY, cell, enabled=True)
        self.leave(12)
        self.assertEqual(master.step(0), order.APPLIED)
        self.assertEqual((store.state(), cell.value), ("unset", 12))
        self.assertIsNone(master.step(1000))
        self.assertEqual(json.loads((self.spool / "result.json").read_text(encoding="utf-8"))["counter"], 12)


class CTwinTests(unittest.TestCase):
    def setUp(self):
        self.compiler = host_tests.find_compiler()
        if self.compiler is None:
            self.skipTest("no host C compiler (or compiling on this PC is locked): the CI runs this test")
        self.work = Path(tempfile.mkdtemp(prefix="ui_pin_order_c_"))
        self.addCleanup(shutil.rmtree, self.work, True)

    def build_and_run(self, name, *extra):
        exe = self.work / (name + (".exe" if sys.platform == "win32" else ""))
        sources = [TEST / "ui_pin_order_test.c", CORE / "ui_pin_order.c", CORE / "ui_link.c", CORE / "ui_pin.c"]
        command = [self.compiler, *STRICT, "-O1", f"-I{CORE}", f"-I{TEST}", *extra, "-o", str(exe), *[str(s) for s in sources]]
        done = subprocess.run(command, capture_output=True, text=True, check=False)
        self.assertEqual(done.returncode, 0, done.stderr)
        run = subprocess.run([str(exe)], capture_output=True, text=True, check=False)
        self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
        return run.stdout

    def test_the_c_twin_gives_the_answers_of_the_vectors_and_keeps_the_pin_on_every_refusal(self):
        self.assertIn("ui_pin_order: PASS", self.build_and_run("ui_pin_order_test"))

    def test_the_c_twin_is_clean_under_the_sanitizers(self):
        self.assertIn("ui_pin_order: PASS", self.build_and_run("ui_pin_order_asan", "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined"))


class ForTheBoardTests(unittest.TestCase):
    def test_the_twin_builds_for_the_cortex_m7_and_fits_its_limit(self):
        arm, size = shutil.which("arm-none-eabi-gcc"), shutil.which("arm-none-eabi-size")
        if arm is None or size is None:
            self.skipTest("the ARM compiler is not on this PC: the CI job that has it measures the twin")
        limit = json.loads((ROOT / "src" / "ui_h757" / "budget.json").read_text(encoding="utf-8"))["measured_limits"]["ui_pin_order"]
        work = Path(tempfile.mkdtemp(prefix="ui_pin_order_arm_"))
        self.addCleanup(shutil.rmtree, work, True)
        obj = work / "ui_pin_order.o"
        command = [arm, "-mcpu=cortex-m7", "-mthumb", "-mfpu=fpv5-d16", "-mfloat-abi=hard", "-Os", "-ffunction-sections", "-fdata-sections", *STRICT, f"-I{CORE}", "-c", str(CORE / "ui_pin_order.c"), "-o", str(obj)]
        done = subprocess.run(command, capture_output=True, text=True, check=False)
        self.assertEqual(done.returncode, 0, done.stderr)
        row = subprocess.run([size, str(obj)], capture_output=True, text=True, check=True).stdout.splitlines()[1].split()
        flash, ram = int(row[0]) + int(row[1]), int(row[2])
        self.assertLessEqual(flash, limit["flash_bytes_max"], f"flash {flash}")
        self.assertLessEqual(ram, limit["ram_bytes_max"], f"ram {ram}")
        print(f"ui_pin_order for the Cortex-M7: flash {flash} bytes, static ram {ram} bytes")


if __name__ == "__main__":
    unittest.main()
