# =============================================================================
# HYDRA-UMC - tests/test_ui_link_spi.py
# Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
# GPL-3.0-or-later - see LICENSE
# =============================================================================
"""The cable between the exchange of the display with the Jetson and SPI3 (tools/ui_link_spi.py, src/ui_h757/core/ui_link_spi.c, config/ui_link_spi.cfg): two transactions with
READY between them, and a simulated host that is late, loses frames, damages them or never answers, with the retries bounded. Runs are deterministic (fixed seeds). Evidence: simulator."""
import re
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))

import ui_link as link  # noqa: E402
import ui_link_spi as cable  # noqa: E402

CORE = ROOT / "src" / "ui_h757" / "core"
READY_CONFIG = cable.Config(ready_known=True)


def status_request(sequence: int) -> bytes:
    import spi_boot_master as boot

    return boot.encode(link.T_STATUS_REQ, sequence)


def make(plan=None, config=None, zone=0):
    jetson = link.FakeJetson(link.make_jpeg(1000), zone_level=zone)
    adapter, wire = cable.build(jetson, plan, config)
    return adapter, wire, jetson


class ConfigTests(unittest.TestCase):
    def test_the_file_and_the_header_say_the_same_as_the_defaults(self):
        file_config = cable.load_config()
        self.assertEqual(file_config, cable.Config())
        header = (CORE / "ui_link_spi.h").read_text(encoding="utf-8")

        def define(name):
            found = re.search(rf"#define UI_LINK_SPI_{name} (\d+)u", header)
            self.assertIsNotNone(found, name)
            return int(found.group(1))

        self.assertEqual(define("READY_KNOWN"), int(file_config.ready_known))
        self.assertEqual(define("MAX_ATTEMPTS"), file_config.max_attempts)
        self.assertEqual(define("READY_TIMEOUT_POLLS"), file_config.ready_timeout_polls)
        self.assertEqual(define("READY_POLL_MS"), file_config.ready_poll_ms)
        self.assertEqual(define("ANSWER_WAIT_MS"), file_config.answer_wait_ms)

    def test_the_window_is_the_longest_frame_of_the_link(self):
        self.assertEqual(cable.WINDOW, link.CONFIG["framing"]["max_payload"] + 10)

    def test_numbers_that_cannot_work_are_refused(self):
        for name, bad in (("max_attempts", 0), ("max_attempts", 11), ("ready_timeout_polls", 0), ("ready_timeout_polls", 100001), ("ready_poll_ms", 101), ("answer_wait_ms", 1001)):
            with self.assertRaises(cable.ConfigError, msg=f"{name}={bad}"):
                cable.Config(**{name: bad})

    def test_a_file_with_a_wrong_switch_or_missing_is_refused(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "x.cfg"
            with self.assertRaises(cable.ConfigError):
                cable.load_config(path)
            path.write_text("[link]\nready_known = 2\nmax_attempts = 3\nready_timeout_polls = 1\nready_poll_ms = 0\nanswer_wait_ms = 0\n", encoding="utf-8")
            with self.assertRaises(cable.ConfigError):
                cable.load_config(path)


class ExchangeTests(unittest.TestCase):
    def test_one_exchange_is_two_transactions_with_ready_between_them(self):
        adapter, wire, _ = make(config=READY_CONFIG)
        answer = adapter.transact(status_request(5))
        self.assertIsNotNone(answer)
        self.assertEqual(link.decode_status(answer, 5).zone_level, 0)
        self.assertEqual(wire.history, ["acquire", "send", "ready", "receive", "release"])
        self.assertEqual((adapter.counters.exchanges, adapter.counters.transactions, adapter.counters.answered, adapter.counters.retries), (1, 2, 1, 0))
        self.assertFalse(wire.holding)

    def test_without_a_ready_line_the_adapter_waits_and_never_reads_it(self):
        adapter, wire, _ = make()
        self.assertIsNotNone(adapter.transact(status_request(1)))
        self.assertNotIn("ready", wire.history)
        self.assertEqual(wire.clock_ms, cable.Config().answer_wait_ms)

    def test_the_answer_is_what_the_host_would_say_without_the_cable(self):
        adapter, _, jetson = make(config=READY_CONFIG, zone=3)
        for sequence in (1, 2, 300, 65535):
            request = status_request(sequence)
            self.assertEqual(adapter.transact(request), jetson.answer(request, 0))

    def test_a_request_that_is_not_a_frame_never_reaches_the_line(self):
        adapter, wire, _ = make()
        self.assertIsNone(adapter.transact(b"\x53\x10"))
        self.assertIsNone(adapter.transact(bytes(cable.WINDOW + 1)))
        self.assertEqual(wire.history, [])
        self.assertEqual(adapter.counters.exchanges, 0)

    def test_the_line_busy_is_not_touched(self):
        adapter, wire, _ = make(cable.FaultPlan(busy_on={1}), READY_CONFIG)
        self.assertIsNone(adapter.transact(status_request(1)))
        self.assertEqual(wire.history, ["busy"])
        self.assertEqual((adapter.counters.line_busy, adapter.counters.exchanges, adapter.counters.gave_up), (1, 0, 0))
        self.assertIsNotNone(adapter.transact(status_request(2)))


class FaultTests(unittest.TestCase):
    def test_a_late_ready_is_waited_for(self):
        adapter, wire, _ = make(cable.FaultPlan(late_on={1}, ready_late_polls=5), READY_CONFIG)
        self.assertIsNotNone(adapter.transact(status_request(1)))
        self.assertEqual(wire.history.count("ready"), 6)
        self.assertEqual(wire.clock_ms, 5 * READY_CONFIG.ready_poll_ms)
        self.assertEqual(adapter.counters.retries, 0)

    def test_a_ready_that_is_too_late_ends_the_exchange_without_another_try(self):
        config = cable.Config(ready_known=True, ready_timeout_polls=4)
        adapter, wire, _ = make(cable.FaultPlan(late_on={1}, ready_late_polls=4), config)
        self.assertIsNone(adapter.transact(status_request(1)))
        self.assertEqual((wire.sends, wire.receives), (1, 0))
        self.assertEqual((adapter.counters.ready_timeouts, adapter.counters.retries, adapter.counters.gave_up), (1, 0, 1))
        self.assertFalse(wire.holding)

    def test_a_ready_that_never_rises(self):
        adapter, wire, _ = make(cable.FaultPlan(never_ready_on={1}), READY_CONFIG)
        self.assertIsNone(adapter.transact(status_request(1)))
        self.assertEqual(wire.history.count("ready"), READY_CONFIG.ready_timeout_polls)
        self.assertEqual(wire.receives, 0)
        self.assertEqual(wire.clock_ms, (READY_CONFIG.ready_timeout_polls - 1) * READY_CONFIG.ready_poll_ms)
        self.assertIsNotNone(adapter.transact(status_request(2)), "the link comes back with the host")

    def test_a_lost_answer_is_asked_for_again(self):
        adapter, _, _ = make(cable.FaultPlan(lose_on={1}), READY_CONFIG)
        self.assertIsNotNone(adapter.transact(status_request(9)))
        c = adapter.counters
        self.assertEqual((c.no_frame, c.retries, c.transactions, c.answered), (1, 1, 4, 1))

    def test_a_damaged_answer_is_asked_for_again_and_never_believed(self):
        adapter, _, _ = make(cable.FaultPlan(corrupt_on={1, 2}), READY_CONFIG)
        answer = adapter.transact(status_request(9))
        self.assertIsNotNone(answer)
        self.assertEqual(link.decode_status(answer, 9).zone_level, 0)
        self.assertEqual((adapter.counters.bad_crc, adapter.counters.retries), (2, 2))

    def test_the_retries_are_bounded(self):
        for attempts in (1, 2, 5):
            config = cable.Config(ready_known=True, max_attempts=attempts)
            adapter, wire, _ = make(cable.FaultPlan(corrupt_on=set(range(1, 100))), config)
            self.assertIsNone(adapter.transact(status_request(1)))
            self.assertEqual(wire.sends, attempts)
            self.assertEqual(adapter.counters.transactions, 2 * attempts)
            self.assertEqual((adapter.counters.retries, adapter.counters.gave_up), (attempts - 1, 1))

    def test_an_answer_to_another_request_is_not_taken(self):
        adapter, _, _ = make(cable.FaultPlan(wrong_sequence_on={1, 2, 3}), READY_CONFIG)
        self.assertIsNone(adapter.transact(status_request(4)))
        self.assertEqual(adapter.counters.wrong_sequence, 3)

    def test_a_length_that_does_not_fit_the_window_is_a_window_without_a_frame(self):
        adapter, _, _ = make(cable.FaultPlan(truncate_on={1}), READY_CONFIG)
        self.assertIsNotNone(adapter.transact(status_request(4)))
        self.assertEqual(adapter.counters.no_frame, 1)

    def test_a_peripheral_that_fails_costs_one_try_each_time(self):
        adapter, wire, _ = make(cable.FaultPlan(fail_send_on={1}, fail_receive_on={1}), READY_CONFIG)
        self.assertIsNotNone(adapter.transact(status_request(4)))
        self.assertEqual((adapter.counters.spi_failures, adapter.counters.retries), (2, 2))
        self.assertEqual(wire.history[-1], "release")

    def test_a_host_that_is_silent_gives_nothing(self):
        adapter, wire, jetson = make(config=READY_CONFIG)
        jetson.mode = "silent"
        self.assertIsNone(adapter.transact(status_request(1)))
        self.assertEqual(adapter.counters.no_frame, READY_CONFIG.max_attempts)
        self.assertFalse(wire.holding)

    def test_the_line_is_always_given_back(self):
        plans = [cable.FaultPlan(never_ready_on={1}), cable.FaultPlan(corrupt_on={1, 2, 3}), cable.FaultPlan(fail_send_on={1, 2, 3}), cable.FaultPlan(fail_receive_on={1, 2, 3})]
        for plan in plans:
            adapter, wire, _ = make(plan, READY_CONFIG)
            adapter.transact(status_request(1))
            self.assertFalse(wire.holding)
            self.assertEqual(wire.history.count("acquire"), wire.history.count("release"))


class LongRunTests(unittest.TestCase):
    def run_master(self, plan, config, steps=400):
        jetson = link.FakeJetson(link.make_jpeg(900, seed=3))
        adapter, wire = cable.build(jetson, plan, config)
        master = link.LinkMaster(host=cable.AdapterHost(adapter), max_jpeg_bytes=link.LIMITS["jpeg_max_factor"] * 900 if "jpeg_max_factor" in link.LIMITS else 4096)
        events = []
        for step in range(steps):
            events += master.step(step * 200)
            wire.clock_ms = step * 200
        return adapter, master, jetson, events

    def test_the_whole_display_exchange_runs_over_the_cable(self):
        adapter, master, jetson, events = self.run_master(cable.FaultPlan(), READY_CONFIG, steps=60)
        self.assertEqual({e[0] for e in events}, {"HB", "SPI_OK"})
        self.assertTrue(master.pictures, "a whole picture came across")
        self.assertTrue(all(p == jetson.picture for p in master.pictures))
        self.assertEqual(adapter.counters.transactions, 2 * adapter.counters.exchanges)
        self.assertEqual(adapter.counters.gave_up, 0)

    def test_a_noisy_line_with_a_fixed_seed_is_the_same_run_every_time_and_never_shows_a_wrong_picture(self):
        plan = lambda: cable.FaultPlan(seed=20240607, p_lose=0.15, p_corrupt=0.15, p_late=0.2, ready_late_polls=7)  # noqa: E731
        first = self.run_master(plan(), READY_CONFIG)
        second = self.run_master(plan(), READY_CONFIG)
        self.assertEqual(first[0].counters, second[0].counters)
        self.assertEqual([len(p) for p in first[1].pictures], [len(p) for p in second[1].pictures])
        self.assertEqual(first[3], second[3])
        c = first[0].counters
        self.assertGreater(c.retries, 0)
        self.assertGreater(c.bad_crc + c.no_frame, 0)
        self.assertTrue(first[1].pictures)
        self.assertTrue(all(p == first[2].picture for p in first[1].pictures), "a damaged chunk never reaches a picture")
        self.assertLessEqual(c.transactions, 2 * c.exchanges * READY_CONFIG.max_attempts)

    def test_a_dead_host_turns_into_link_errors_and_comes_back(self):
        jetson = link.FakeJetson(link.make_jpeg(900))
        adapter, wire = cable.build(jetson, None, READY_CONFIG)
        master = link.LinkMaster(host=cable.AdapterHost(adapter), max_jpeg_bytes=4096)
        jetson.mode = "silent"
        self.assertEqual([e[0] for e in master.step(0)], ["SPI_ERR"])
        jetson.mode = "ok"
        self.assertEqual([e[0] for e in master.step(10_000)], ["HB", "SPI_OK"])

    def test_a_host_that_hangs_in_the_middle_of_a_picture_costs_the_picture_only(self):
        jetson = link.FakeJetson(link.make_jpeg(1000))
        adapter, wire = cable.build(jetson, None, READY_CONFIG)
        master = link.LinkMaster(host=cable.AdapterHost(adapter), max_jpeg_bytes=4096)
        jetson.mode = "hang_in_picture"
        events = master.step(0)
        self.assertIn("HB", [e[0] for e in events])
        self.assertEqual(master.pictures, [])
        self.assertFalse(wire.holding)


class SourceGuards(unittest.TestCase):
    def test_the_unit_is_off_as_it_ships_and_has_no_hal_and_no_allocation(self):
        header = (CORE / "ui_link_spi.h").read_text(encoding="utf-8")
        source = (CORE / "ui_link_spi.c").read_text(encoding="utf-8")
        self.assertRegex(header, r"#ifndef HYDRA_UI_LINK_SPI\s+#define HYDRA_UI_LINK_SPI 0")
        self.assertIn("#if HYDRA_UI_LINK_SPI", source)
        for text in (header, source):
            self.assertNotIn("stm32h7xx_hal", text)
            self.assertNotRegex(text, r"\b(malloc|calloc|realloc|free)\s*\(")

    def test_the_retries_have_the_limit_of_the_python_twin(self):
        source = (CORE / "ui_link_spi.c").read_text(encoding="utf-8")
        low, high = cable.LIMITS["max_attempts"]
        self.assertIn(f"cfg->max_attempts < {low}u || cfg->max_attempts > {high}u", source)
        low, high = cable.LIMITS["ready_timeout_polls"]
        self.assertIn(f"cfg->ready_timeout_polls < {low}u || cfg->ready_timeout_polls > {high}u", source)
        self.assertIn(f"cfg->ready_poll_ms > {cable.LIMITS['ready_poll_ms'][1]}u", source)
        self.assertIn(f"cfg->answer_wait_ms > {cable.LIMITS['answer_wait_ms'][1]}u", source)


if __name__ == "__main__":
    unittest.main()
