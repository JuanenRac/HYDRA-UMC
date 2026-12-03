# =============================================================================
# HYDRA-UMC - tests/test_sdram_pins.py
# Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
# GPL-3.0-or-later - see LICENSE
# =============================================================================
"""The pins of the FMC towards the SDRAM: config/sdram_pins.cfg, its reader (tools/sdram_pins.py) and its C twin (src/mcu_stm32h757/Common/fmc_pins.h) say the same pins in the same order; the
pairs of chip select and clock enable and the byte lanes are those the profile reads from the netlist (docs/platform_profiles.json); the masks of the plan that the C tests expect are the ones
this reader computes; the use of the pins by the CM7 ships off; and the C tests are registered in both runners. The header and the driver are run by tests/test_fmc_pins.c and
tests/test_sdram_fmc_pins.c. Evidence: simulator."""
import json
import re
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))

import sdram_pins as sp  # noqa: E402

HEADER = (ROOT / "src/mcu_stm32h757/Common/fmc_pins.h").read_text(encoding="utf-8")
PROFILE = json.loads((ROOT / "docs/platform_profiles.json").read_text(encoding="utf-8"))


def c_table(name: str) -> list[tuple[int, int]]:
    body = re.search(rf"static const uint8_t {name}\[\d+\] = \{{(.*?)\}};", HEADER, re.S)
    assert body, name
    return [(int(a), int(b)) for a, b in re.findall(r"FMCP_PIN\((\d+)U, (\d+)U\)", body.group(1))]


def expected_in(path: str, name: str) -> list[tuple[int, int]]:
    text = (ROOT / path).read_text(encoding="utf-8")
    match = re.search(rf"{name}\[\] = \{{(.*?)\}};", text, re.S)
    assert match, name
    return [(int(a), int(b, 16)) for a, b in re.findall(r"\{(\d+)[uU], (0x[0-9A-Fa-f]+)[uU]\}", match.group(1))]


def sdram_profile() -> dict:
    found = []

    def walk(node):
        if isinstance(node, dict):
            if "bank_pins" in node:
                found.append(node)
            for value in node.values():
                walk(value)
        elif isinstance(node, list):
            for value in node:
                walk(value)

    walk(PROFILE)
    assert len(found) == 1
    return found[0]


class TheFileAndTheHeader(unittest.TestCase):
    def test_the_file_is_usable_and_has_the_sizes_of_the_board(self):
        pins = sp.load()
        self.assertEqual(sp.problems(pins), [])
        self.assertEqual(pins["alternate"], 12)
        self.assertEqual(len(pins["data"]), 32)

    def test_the_header_has_the_pins_of_the_file_in_the_same_order(self):
        pins = sp.load()
        self.assertEqual(c_table("FMCP_DATA"), pins["data"])
        self.assertEqual(c_table("FMCP_ADDRESS"), pins["address"])
        self.assertEqual(c_table("FMCP_BANK_ADDRESS"), pins["bank_address"])
        self.assertEqual(c_table("FMCP_BYTE_LANES"), pins["byte_lanes"])
        self.assertEqual(c_table("FMCP_CONTROL"), pins["control"])
        self.assertEqual(c_table("FMCP_BANK1"), pins["bank1"])
        self.assertEqual(c_table("FMCP_BANK2"), pins["bank2"])
        self.assertEqual(int(re.search(r"#define FMCP_ALTERNATE (\d+)U", HEADER).group(1)), pins["alternate"])
        self.assertEqual(int(re.search(r"#define FMCP_PORT_COUNT (\d+)U", HEADER).group(1)), sp.PORT_COUNT)

    def test_the_banks_and_the_byte_lanes_are_those_of_the_profile(self):
        profile = sdram_profile()
        pins = sp.load()
        for bank in ("bank1", "bank2"):
            want = profile["bank_pins"][bank]
            self.assertEqual(pins[bank], [sp.parse_pin(want["cs"]), sp.parse_pin(want["cke"])], bank)
        lanes = profile["byte_lanes"]
        self.assertEqual(pins["byte_lanes"], [sp.parse_pin(lanes[f"nbl{i}"]) for i in range(4)])
        self.assertEqual(profile["bus_width_bits"], 32)
        self.assertEqual(profile["row_bits"], len(pins["address"]))
        self.assertEqual(profile["internal_banks"], 2 ** len(pins["bank_address"]))

    def test_the_data_pins_are_those_of_the_documented_first_sixteen_lines(self):
        text = (ROOT / "docs/HYDRA-UMC_PINOUT.txt").read_text(encoding="utf-8")
        pins = sp.load()
        for index, (port, pin) in enumerate(pins["data"][:16]):
            self.assertRegex(text, rf"FMC_D{index}\s*:\s*P{chr(65 + port)}{pin}\b", index)
        for index, (port, pin) in enumerate(pins["address"]):
            self.assertRegex(text, rf"FMC_A{index}\s*:\s*P{chr(65 + port)}{pin}\b", index)


class ThePlan(unittest.TestCase):
    def test_the_masks_the_c_tests_expect_are_the_ones_of_the_reader(self):
        pins = sp.load()
        self.assertEqual(expected_in("tests/test_fmc_pins.c", "EXPECT_32_BANK1"), sp.plan(pins, 32, True, False))
        self.assertEqual(expected_in("tests/test_fmc_pins.c", "EXPECT_32_BOTH"), sp.plan(pins, 32, True, True))
        self.assertEqual(expected_in("tests/test_fmc_pins.c", "EXPECT_16_BANK1"), sp.plan(pins, 16, True, False))
        self.assertEqual(sp.plan(pins, 8, True, False), [])

    def test_the_driver_test_expects_the_plan_of_the_profile_banks(self):
        text = (ROOT / "tests/test_sdram_fmc_pins.c").read_text(encoding="utf-8")
        pins = sp.load()
        base = dict(sp.plan(pins, 32, True, False))
        both = dict(sp.plan(pins, 32, True, True))
        for port in (2, 3, 4, 5, 6, 8):
            self.assertEqual(base[port], both[port])
            self.assertIn(f"{{{port}u, 0x{base[port]:04X}u}}", text)
        self.assertIn(f"{{7u, 0x{base[7]:04X}u}}", text)  # bank 1 alone
        self.assertIn(f"{{7u, 0x{both[7]:04X}u}}", text)  # both banks

    def test_the_write_enable_is_the_only_pin_with_two_places_and_its_choice_is_written_down(self):
        text = (ROOT / "config/sdram_pins.cfg").read_text(encoding="utf-8")
        self.assertIn("sdnwe = PC0", text)
        self.assertIn("PH5", text)  # the other place the chip has for it, named in the comment

    def test_a_bad_table_is_refused(self):
        good = sp.load()
        bad = {**good, "data": good["data"][:-1]}
        self.assertEqual(sp.problems(bad), ["data has 31 pins, not 32"])
        bad = {**good, "bank2": [good["bank1"][0], good["bank2"][1]]}
        self.assertEqual(sp.problems(bad), ["a pin is named twice"])
        bad = {**good, "alternate": 16}
        self.assertEqual(sp.problems(bad), ["alternate function above 15"])
        for text in ("PZ1", "P", "D14", "PD16", "PD1x", "PL3"):
            with self.assertRaises(ValueError):
                sp.parse_pin(text)

    def test_the_reader_takes_the_pins_from_the_file(self):
        base = (ROOT / "config/sdram_pins.cfg").read_text(encoding="utf-8")
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "sdram_pins.cfg"
            path.write_text(base.replace("sdnwe = PC0", "sdnwe = PH5"), encoding="utf-8")
            self.assertEqual(sp.load(path)["control"][3], (7, 5))


class Shipping(unittest.TestCase):
    def test_the_pins_ship_off_and_are_set_up_before_the_controller(self):
        header = (ROOT / "src/mcu_stm32h757/CM7/SdramFmc.h").read_text(encoding="utf-8")
        self.assertRegex(header, r"#ifndef HYDRA_SDRAM_FMC_PINS\n#define HYDRA_SDRAM_FMC_PINS 0\n#endif")
        source = (ROOT / "src/mcu_stm32h757/CM7/SdramFmc.c").read_text(encoding="utf-8")
        start = source.split("int SdramFmc_Start(void)", 1)[1]
        self.assertLess(start.index("SdramFmc_SetupPins"), start.index("__HAL_RCC_FMC_CLK_ENABLE"))
        self.assertLess(start.index("SDRAMFMC_E_PINS"), start.index("Sdram_Start"))

    def test_the_c_tests_are_in_both_runners_and_the_header_has_a_floor(self):
        host = (ROOT / "tools/host_tests.py").read_text(encoding="utf-8")
        build = (ROOT / "tools/build_firmware.py").read_text(encoding="utf-8")
        floors = (ROOT / "tools/host_coverage_floor.json").read_text(encoding="utf-8")
        for test in ("test_fmc_pins", "test_sdram_fmc_pins"):
            self.assertIn(f"tests/{test}.c", host)
            self.assertIn(test, build)
        self.assertIn("Common/fmc_pins.h", floors)
        self.assertIn("HYDRA_SDRAM_FMC_PINS=1", host)
        self.assertIn("HYDRA_SDRAM_FMC_PINS=1", build)


if __name__ == "__main__":
    unittest.main()
