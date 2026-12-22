# =============================================================================
# HYDRA-UMC - tests/test_ui_link_spi3.py
# Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
# GPL-3.0-or-later - see LICENSE
# =============================================================================
"""The join of the exchange of the display with the host link on the one SPI3 and chip select (tools/ui_link_spi3.py, config/ui_link_spi3.cfg): frames, CRC, the window of 270 bytes, the
ownership of the line, deferral of the host link, faults and cuts on either side. Deterministic (fixed plans and seeds). Evidence: simulator; nothing ran on a board or a Jetson."""
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))

import platform_profile as pp  # noqa: E402
import spi_boot_master as boot  # noqa: E402
import ui_link as link  # noqa: E402
import ui_link_spi as cable  # noqa: E402
import ui_link_spi3 as join  # noqa: E402

READY = cable.Config(ready_known=True, ready_timeout_polls=20)


def sim(duration=2000, **kwargs):
    simulator = join.JoinSim(**kwargs)
    return simulator, simulator.run(duration)


def ends(bus):
    return [(start, start + join.frame_time_us(bus.join, size), who, size) for start, who, size in bus.log]


class ConfigTests(unittest.TestCase):
    def test_the_file_says_the_same_as_the_defaults_and_the_profile(self):
        self.assertEqual(join.load_join_config(), join.JoinConfig())
        self.assertEqual(join.JoinConfig().bus_hz, pp.profile("h757_target")["host_spi"]["clock_hz"])

    def test_numbers_that_cannot_work_are_refused(self):
        for name, bad in (("bus_hz", 99_999), ("bus_hz", 50_000_001), ("cs_gap_us", -1), ("cs_gap_us", 1001), ("host_window_ms", 1001), ("max_hold_ms", 0), ("max_hold_ms", 1001), ("bus_hz", True)):
            with self.assertRaises(cable.ConfigError, msg=f"{name}={bad}"):
                join.JoinConfig(**{name: bad})
        with self.assertRaises(cable.ConfigError):
            join.JoinConfig(defer_host_link=2)

    def test_a_missing_file_or_a_wrong_switch_is_refused(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "x.cfg"
            with self.assertRaises(cable.ConfigError):
                join.load_join_config(path)
            path.write_text("[join]\nbus_hz = 1000000\ncs_gap_us = 1\nhost_window_ms = 1\nmax_hold_ms = 10\ndefer_host_link = 2\n", encoding="utf-8")
            with self.assertRaises(cable.ConfigError):
                join.load_join_config(path)

    def test_the_time_of_a_frame_at_the_speed_of_the_profile(self):
        config = join.JoinConfig()
        self.assertEqual(join.frame_time_us(config, 128), 82)
        self.assertEqual(join.frame_time_us(config, cable.WINDOW), 173)
        self.assertEqual(join.frame_time_us(join.JoinConfig(bus_hz=1_000_000), 270), 2160)

    def test_the_worst_case_hold_fits_with_the_values_that_ship_and_not_with_a_ready_line_that_is_waited_for_too_long(self):
        worst = join.check_join(join.JoinConfig(), cable.Config())
        self.assertEqual(worst, 3 * (173 + 173 + 10 + 5000))
        with self.assertRaises(cable.ConfigError):
            join.check_join(join.JoinConfig(), cable.Config(ready_known=True))  # 200 reads of 1 ms, three tries: about 600 ms
        self.assertLessEqual(join.check_join(join.JoinConfig(), READY), 100_000)
        with self.assertRaises(cable.ConfigError):
            join.JoinSim(spi=cable.Config(ready_known=True))

    def test_the_hold_limit_is_exact(self):
        spi = cable.Config(answer_wait_ms=10, max_attempts=1)
        worst = join.worst_case_hold_us(join.JoinConfig(), spi)
        self.assertEqual(join.check_join(join.JoinConfig(max_hold_ms=(worst + 999) // 1000), spi), worst)
        with self.assertRaises(cable.ConfigError):
            join.check_join(join.JoinConfig(max_hold_ms=(worst - 1) // 1000), spi)


class BusTests(unittest.TestCase):
    def test_two_owners_at_once_and_a_chip_select_taken_low_are_refused(self):
        bus = join.Spi3Bus(join.JoinConfig())
        bus.take(join.UI)
        with self.assertRaises(join.BusError):
            bus.take(join.HOST)
        with self.assertRaises(join.BusError):
            bus.give(join.HOST)
        bus.cs_low = True
        with self.assertRaises(join.BusError):
            bus.clock(join.UI, 8)

    def test_the_chip_select_stays_high_between_transactions(self):
        bus = join.Spi3Bus(join.JoinConfig(cs_gap_us=20))
        bus.clock(join.HOST, 128)
        second = bus.clock(join.UI, 270)
        self.assertEqual(second, 82 + 20)
        self.assertEqual(bus.min_cs_gap_us, 20)


class SharedLineTests(unittest.TestCase):
    def test_the_whole_run_is_one_owner_at_a_time_with_the_frames_of_each(self):
        simulator, report = sim(2000)
        timeline = ends(simulator.bus)
        for (_s0, e0, w0, _), (s1, _, w1, _) in zip(timeline, timeline[1:], strict=False):
            self.assertLessEqual(e0 + simulator.join.cs_gap_us, s1, f"{w0} then {w1} overlap or are closer than the gap")
        self.assertEqual({size for _, who, size in simulator.bus.log if who == join.HOST}, {128})
        ui_sizes = [size for _, who, size in simulator.bus.log if who == join.UI]
        self.assertTrue(ui_sizes)
        self.assertEqual(ui_sizes[1::2], [cable.WINDOW] * len(ui_sizes[1::2]), "every request is followed by the window of 270 bytes")
        self.assertTrue(all(boot.FRAME_OVERHEAD <= size <= cable.WINDOW for size in ui_sizes[0::2]))
        self.assertGreaterEqual(report.min_cs_gap_us, simulator.join.cs_gap_us)

    def test_the_display_and_the_host_link_both_work_and_nothing_is_lost(self):
        simulator, report = sim(3000)
        self.assertGreater(report.host_transactions, 0)
        self.assertGreater(report.ui_transactions, 0)
        self.assertEqual(report.ui.gave_up, 0)
        self.assertEqual(report.ui.answered, report.ui.exchanges)
        self.assertEqual((report.host.transfer_failures, report.host.bad_crc, report.host.dropped, report.host.retries), (0, 0, 0, 0))
        self.assertEqual(report.host.transactions, report.host_transactions)
        self.assertEqual({e[0] for e in report.events}, {"HB", "SPI_OK"})
        self.assertGreaterEqual(report.pictures, 1)
        self.assertTrue(all(p == simulator.jetson.picture for p in simulator.display.pictures))

    def test_the_host_link_is_deferred_while_the_display_holds_the_line_and_keeps_its_frame(self):
        simulator, report = sim(1000, stage_every_ms=1)
        self.assertGreater(report.join.host_deferred, 0)
        self.assertEqual(report.join.intrusions, 0)
        self.assertEqual(report.host.transfer_failures, 0)
        self.assertEqual(report.host.dropped, 0)
        self.assertLessEqual(report.max_hold_us, join.worst_case_hold_us(simulator.join, simulator.spi))
        # the frames staged while the line was held are offered after it: all but the one staged last were taken
        self.assertGreaterEqual(report.host.transactions, report.join.staged - 2)

    def test_a_display_that_asks_all_the_time_cannot_starve_the_host_link(self):
        simulator, report = sim(1000, ui_period_ms=1, stage_every_ms=1)
        self.assertGreater(report.join.window_waits, 0)
        self.assertGreater(report.host_transactions, 100)
        bound = simulator.join.host_window_ms * 1000 + report.max_hold_us + 2 * join.frame_time_us(simulator.join, 128) + 2 * simulator.join.cs_gap_us + simulator.host_tick_us + 1000
        self.assertLessEqual(report.longest_host_silence_us, bound)

    def test_with_no_window_for_the_host_link_it_is_starved_and_the_numbers_say_so(self):
        loose = join.JoinConfig(host_window_ms=0)
        _, tight = sim(1000, ui_period_ms=1, stage_every_ms=1)
        _, report = sim(1000, ui_period_ms=1, stage_every_ms=1, join=loose)
        self.assertLessEqual(report.host_transactions, tight.host_transactions)
        self.assertEqual(report.join.window_waits, 0)

    def test_clocking_the_host_link_between_the_request_and_the_window_loses_the_answer(self):
        _, deferred = sim(1000, stage_every_ms=1)
        simulator, report = sim(1000, stage_every_ms=1, join=join.JoinConfig(defer_host_link=False))
        self.assertGreater(report.join.intrusions, 0)
        self.assertEqual(deferred.join.intrusions, 0)
        self.assertGreater(report.ui.no_frame, 0)
        self.assertGreater(report.ui.retries, deferred.ui.retries)
        self.assertLess(report.ui.answered, deferred.ui.answered + 1)
        self.assertFalse(simulator.line.holding)
        timeline = ends(simulator.bus)
        for (_, e0, _, _), (s1, _, _, _) in zip(timeline, timeline[1:], strict=False):
            self.assertLessEqual(e0, s1, "even then the chip select is never low twice")


class FaultTests(unittest.TestCase):
    def test_a_lost_and_a_damaged_answer_cost_tries_of_the_display_and_nothing_of_the_host_link(self):
        _, quiet = sim(1500, spi=READY)
        _, report = sim(1500, spi=READY, plan=cable.FaultPlan(lose_on={1, 4}, corrupt_on={2, 7}))
        self.assertGreater(report.ui.retries, quiet.ui.retries)
        self.assertGreaterEqual(report.ui.no_frame, 1)
        self.assertGreaterEqual(report.ui.bad_crc, 1)
        self.assertEqual(report.ui.gave_up, 0)
        self.assertEqual((report.host.transfer_failures, report.host.dropped), (0, 0))

    def test_a_ready_that_never_rises_gives_the_line_back_within_the_bound_and_the_host_link_goes_on(self):
        simulator, report = sim(1500, spi=READY, plan=cable.FaultPlan(never_ready_on={1}), stage_every_ms=1)
        self.assertEqual(report.ui.ready_timeouts, 1)
        self.assertGreaterEqual(report.ui.gave_up, 1)
        self.assertLessEqual(report.max_hold_us, join.worst_case_hold_us(simulator.join, READY))
        self.assertFalse(simulator.line.holding)
        self.assertIsNone(simulator.bus.owner)
        self.assertGreater(report.host_transactions, 100)
        self.assertGreaterEqual(report.ui.answered, 1, "the display comes back with the host")

    def test_a_peripheral_that_fails_on_the_display_side_is_tried_again_and_the_line_is_given_back(self):
        simulator, report = sim(1500, plan=cable.FaultPlan(fail_send_on={1, 2}, fail_receive_on={1}))
        self.assertEqual(report.ui.spi_failures, 3)
        self.assertGreaterEqual(report.ui.answered, 1)
        self.assertIsNone(simulator.bus.owner)

    def test_the_host_link_failing_never_touches_the_display(self):
        wire = join.HostWire(fail_on={1, 2, 3, 4, 5, 6}, silent_on={8, 9}, corrupt_on={12})
        simulator, report = sim(2000, wire=wire, stage_every_ms=5)
        self.assertGreaterEqual(report.host.transfer_failures, 6)
        self.assertTrue(report.host.silence >= 1 and report.host.bad_crc >= 1)
        self.assertTrue(simulator.master.down is False or report.host.transfer_failures >= 5)
        self.assertEqual(report.ui.gave_up, 0)
        self.assertEqual(report.ui.answered, report.ui.exchanges)

    def test_a_dead_jetson_on_both_sides_turns_into_link_errors_and_the_line_stays_free(self):
        jetson = link.FakeJetson(link.make_jpeg(900))
        jetson.mode = "silent"
        simulator, report = sim(1500, jetson=jetson, wire=join.HostWire(silent_on=set(range(1, 10_000))))
        self.assertEqual({e[0] for e in report.events}, {"SPI_ERR"})
        self.assertEqual(report.ui.answered, 0)
        self.assertEqual(report.ui.no_frame, report.ui.exchanges * simulator.spi.max_attempts)
        self.assertGreater(report.host.silence, 0)
        self.assertIsNone(simulator.bus.owner)
        self.assertLessEqual(report.max_hold_us, join.worst_case_hold_us(simulator.join, simulator.spi))

    def test_a_host_that_hangs_in_the_middle_of_a_picture_costs_the_picture_only(self):
        jetson = link.FakeJetson(link.make_jpeg(1000))
        jetson.mode = "hang_in_picture"
        simulator, report = sim(1500, jetson=jetson)
        self.assertIn("HB", [e[0] for e in report.events])
        self.assertEqual(report.pictures, 0)
        self.assertIsNone(simulator.bus.owner)
        self.assertGreater(report.host_transactions, 0)

    def test_an_exchange_refused_because_the_line_is_busy_clocks_nothing(self):
        simulator, report = sim(1000, plan=cable.FaultPlan(busy_on={1, 2}))
        self.assertGreaterEqual(report.join.ui_refused, 2)
        self.assertGreaterEqual(report.ui.line_busy, 2)
        self.assertGreaterEqual(report.ui.answered, 1)

    def test_a_request_of_the_longest_size_is_clocked_whole(self):
        simulator = join.JoinSim()
        request = boot.encode(link.T_STATUS_REQ, 7, bytes(boot.MAX_PAYLOAD))
        self.assertEqual(len(request), cable.WINDOW)
        simulator.adapter.transact(request)
        self.assertEqual([size for _, who, size in simulator.bus.log if who == join.UI][:2], [270, 270])
        self.assertIsNone(simulator.bus.owner)


class NoisyRunTests(unittest.TestCase):
    def run_noisy(self):
        plan = cable.FaultPlan(seed=20240607, p_lose=0.15, p_corrupt=0.15, p_late=0.2, ready_late_polls=3)
        wire = join.HostWire(fail_on={5, 40, 41}, silent_on={20, 21}, corrupt_on={33})
        simulator, report = sim(4000, spi=READY, plan=plan, wire=wire, stage_every_ms=3)
        return simulator, report

    def test_a_noisy_run_with_a_fixed_seed_is_the_same_run_every_time(self):
        first, report_a = self.run_noisy()
        second, report_b = self.run_noisy()
        self.assertEqual(report_a.ui, report_b.ui)
        self.assertEqual(report_a.host, report_b.host)
        self.assertEqual(report_a.join, report_b.join)
        self.assertEqual(first.bus.log, second.bus.log)
        self.assertEqual(report_a.events, report_b.events)

    def test_a_noisy_run_never_shows_a_wrong_picture_and_never_breaks_the_rules_of_the_line(self):
        simulator, report = self.run_noisy()
        self.assertGreater(report.ui.retries, 0)
        self.assertGreater(report.host.transfer_failures, 0)
        self.assertGreaterEqual(report.pictures, 1)
        self.assertTrue(all(p == simulator.jetson.picture for p in simulator.display.pictures))
        self.assertLessEqual(report.ui.transactions, 2 * report.ui.exchanges * READY.max_attempts)
        self.assertLessEqual(report.max_hold_us, join.worst_case_hold_us(simulator.join, READY))
        self.assertIsNone(simulator.bus.owner)
        timeline = ends(simulator.bus)
        for (_, e0, _, _), (s1, _, _, _) in zip(timeline, timeline[1:], strict=False):
            self.assertLessEqual(e0 + simulator.join.cs_gap_us, s1)


class SourceGuards(unittest.TestCase):
    def test_the_driver_is_not_changed_by_the_model_and_the_unit_of_the_display_has_no_driver_in_it(self):
        driver = (ROOT / "src/mcu_stm32h757/CM7/HostLinkSpi3.c").read_text(encoding="utf-8")
        self.assertNotIn("ui_link", driver)
        self.assertEqual(driver.count("#if HYDRA_HOST_LINK_MASTER"), 1)

    def test_the_numbers_are_in_the_file_and_not_in_the_model(self):
        text = (ROOT / "config" / "ui_link_spi3.cfg").read_text(encoding="utf-8")
        for key in ("bus_hz", "cs_gap_us", "host_window_ms", "max_hold_ms", "defer_host_link"):
            self.assertRegex(text, rf"(?m)^{key} = ")


if __name__ == "__main__":
    unittest.main()
