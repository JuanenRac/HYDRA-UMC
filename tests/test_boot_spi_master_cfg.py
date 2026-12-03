# =============================================================================
# HYDRA-UMC - tests/test_boot_spi_master_cfg.py
# Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
# GPL-3.0-or-later - see LICENSE
# =============================================================================
"""config/boot_spi_master.cfg, its reader (tools/boot_spi_master_cfg.py) and its C twin (src/mcu_stm32h757/Common/boot_spi_master_cfg.h) say the same numbers, refuse the same sets, and the
mode ships off with the READY line not wired. The header itself is run by tests/test_boot_spi_master_cfg.c. Evidence: simulator."""
import json
import re
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))

import boot_spi_master_cfg as bsc  # noqa: E402

HEADER = (ROOT / "src/mcu_stm32h757/Common/boot_spi_master_cfg.h").read_text(encoding="utf-8")


def define(name: str) -> int:
    match = re.search(rf"#define {name} (\d+)U", HEADER)
    assert match, name
    return int(match.group(1))


class TheFileAndTheHeader(unittest.TestCase):
    def test_the_file_is_the_starting_values_of_the_header(self):
        cfg = bsc.load()
        self.assertEqual(cfg["ready_timeout_polls"], define("BSMC_READY_TIMEOUT_POLLS"))
        self.assertEqual(cfg["ready_poll_ms"], define("BSMC_READY_POLL_MS"))
        self.assertEqual(cfg["ready_known"], define("BSMC_READY_KNOWN"))
        self.assertEqual(cfg["ready_port"], define("BSMC_READY_PORT"))
        self.assertEqual(cfg["ready_pin"], define("BSMC_READY_PIN"))
        self.assertEqual(cfg["answer_wait_ms"], define("BSMC_ANSWER_WAIT_MS"))
        self.assertEqual(cfg["prescaler"], define("BSMC_PRESCALER"))
        self.assertEqual(cfg["transfer_timeout_ms"], define("BSMC_TRANSFER_TIMEOUT_MS"))

    def test_the_limits_of_the_reader_are_those_of_the_header(self):
        self.assertEqual(bsc.PORT_COUNT, define("BSMC_PORT_COUNT"))
        self.assertEqual(bsc.POLLS_MAX, define("BSMC_POLLS_MAX"))
        self.assertEqual(bsc.POLL_MS_MAX, define("BSMC_POLL_MS_MAX"))
        self.assertEqual(bsc.ANSWER_WAIT_MAX_MS, define("BSMC_ANSWER_WAIT_MAX_MS"))
        self.assertEqual(bsc.TIMEOUT_MAX_MS, define("BSMC_TIMEOUT_MAX_MS"))

    def test_the_starting_values_are_usable_and_the_ready_line_is_not_wired(self):
        cfg = bsc.load()
        self.assertEqual(bsc.problems(cfg), [])
        self.assertEqual(cfg["ready_known"], 0)

    def test_the_spi3_pins_of_the_reader_are_those_of_the_profile(self):
        def find(node):
            if isinstance(node, dict):
                if "host_spi" in node:
                    yield node["host_spi"]
                for value in node.values():
                    yield from find(value)
            elif isinstance(node, list):
                for value in node:
                    yield from find(value)

        profile = json.loads((ROOT / "docs/platform_profiles.json").read_text(encoding="utf-8"))
        found = list(find(profile))
        self.assertTrue(found)
        for host_spi in found:
            pins = {bsc.parse_pin(host_spi["pins"][name][1:]) for name in ("sck", "miso", "mosi", "nss")}
            self.assertEqual(pins, bsc.SPI3_PINS)

    def test_the_header_keeps_the_same_four_pins_out_of_the_ready_line(self):
        self.assertIn("pin == 15U", HEADER)  # PA15, the chip select
        self.assertIn("pin >= 3U && pin <= 5U", HEADER)  # PB3, PB4, PB5

    def test_the_file_reads_a_wired_line_and_an_empty_one(self):
        base = (ROOT / "config/boot_spi_master.cfg").read_text(encoding="utf-8")
        self.assertIn("ready_pin =\n", base)
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "boot_spi_master.cfg"
            path.write_text(base.replace("ready_pin =\n", "ready_pin = G10\n"), encoding="utf-8")
            cfg = bsc.load(path)
            self.assertEqual((cfg["ready_known"], cfg["ready_port"], cfg["ready_pin"]), (1, 6, 10))
            self.assertEqual(bsc.problems(cfg), [])
            path.write_text(base.replace("ready_pin =\n", "ready_pin = B4\n"), encoding="utf-8")
            self.assertEqual(bsc.problems(bsc.load(path)), ["the READY pin is a pin of SPI3"])
            path.write_text(base.replace("ready_pin =\n", "ready_pin = Z99\n"), encoding="utf-8")
            with self.assertRaises(ValueError):
                bsc.load(path)
            path.write_text(base.replace("ready_pin =\n", "ready_pin = 7\n"), encoding="utf-8")
            with self.assertRaises(ValueError):
                bsc.load(path)


class WhatIsRefused(unittest.TestCase):
    def test_every_bad_set_is_refused_for_its_own_reason(self):
        good = bsc.load()
        cases = (
            ({"ready_timeout_polls": 0}, "ready_timeout_polls"),
            ({"ready_timeout_polls": bsc.POLLS_MAX + 1}, "ready_timeout_polls"),
            ({"ready_poll_ms": bsc.POLL_MS_MAX + 1}, "ready_poll_ms"),
            ({"answer_wait_ms": bsc.ANSWER_WAIT_MAX_MS + 1}, "answer_wait_ms"),
            ({"prescaler": 1}, "prescaler"),
            ({"prescaler": 3}, "prescaler"),
            ({"prescaler": 512}, "prescaler"),
            ({"transfer_timeout_ms": 0}, "transfer_timeout_ms"),
            ({"transfer_timeout_ms": bsc.TIMEOUT_MAX_MS + 1}, "transfer_timeout_ms"),
            ({"ready_known": 2}, "ready_known"),
            ({"ready_known": 1, "ready_port": bsc.PORT_COUNT}, "outside the chip"),
            ({"ready_known": 1, "ready_pin": 16}, "outside the chip"),
            ({"ready_known": 1, "ready_port": 0, "ready_pin": 15}, "SPI3"),
            ({"ready_known": 1, "ready_port": 1, "ready_pin": 3}, "SPI3"),
        )
        for change, word in cases:
            found = bsc.problems({**good, **change})
            self.assertEqual(len(found), 1, change)
            self.assertIn(word, found[0], change)

    def test_the_good_edges_are_accepted(self):
        good = bsc.load()
        for change in ({"prescaler": 2}, {"prescaler": 256}, {"ready_poll_ms": 0}, {"answer_wait_ms": 0}, {"ready_known": 1, "ready_port": 1, "ready_pin": 6},
                       {"ready_timeout_polls": bsc.POLLS_MAX}):
            self.assertEqual(bsc.problems({**good, **change}), [], change)

    def test_a_pin_that_is_not_read_is_not_checked(self):
        self.assertEqual(bsc.problems({**bsc.load(), "ready_known": 0, "ready_port": 99}), [])

    def test_the_host_test_is_registered_in_both_runners(self):
        self.assertIn("tests/test_boot_spi_master_cfg.c", (ROOT / "tools/host_tests.py").read_text(encoding="utf-8"))
        self.assertIn("test_boot_spi_master_cfg", (ROOT / "tools/build_firmware.py").read_text(encoding="utf-8"))
        self.assertIn("boot_spi_master_cfg.h", (ROOT / "tools/host_coverage_floor.json").read_text(encoding="utf-8"))


if __name__ == "__main__":
    unittest.main()
