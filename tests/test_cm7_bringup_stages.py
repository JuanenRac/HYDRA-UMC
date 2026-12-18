# =============================================================================
# HYDRA-UMC - tests/test_cm7_bringup_stages.py
# Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
# GPL-3.0-or-later - see LICENSE
# =============================================================================
"""The stages of the peripherals of the start-up of the CM7 (ADC, DAC, I2C1 to I2C3, SPI6, USB host, DSI, HASH and the cycle counter of the PIN bench): every unit they start is off as
it ships, the stages are in the runners and in the compile check, the main of the CM7 still calls nothing but the list, the starting values written into the list are the ones of the
files in config/, and the switch table and the bench say what they do. The C test itself is tests/test_cm7_bringup_stages.c. Evidence: simulator."""
from __future__ import annotations

import configparser
import re
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))

import adc_plan  # noqa: E402
import dac_plan  # noqa: E402
import dsi_plan  # noqa: E402
import i2c_plan  # noqa: E402
import usb_host_plan  # noqa: E402

CM7 = ROOT / "src/mcu_stm32h757/CM7"
STAGES = (
    ("HYDRA_ADC_CM7", "AdcReader", "ADC"),
    ("HYDRA_DAC_CM7", "DacOut", "DAC"),
    ("HYDRA_I2C_BUSES_CM7", "I2cBuses", "I2C_BUSES"),
    ("HYDRA_TMC_CARD_SPI6", "TmcCardSpi6", "SPI6"),
    ("HYDRA_USB_HOST_CM7", "UsbHostFs", "USB_HOST"),
    ("HYDRA_DSI_HOST", "DsiHost", "DSI"),
    ("HYDRA_PIN_HASH_CM7", "HashCm7", "HASH"),
    ("HYDRA_PIN_BENCH_CM7", "PinBenchCm7", "PIN_BENCH"),
)


def read(path: Path) -> str:
    return path.read_text(encoding="utf-8")


def numbers(source: str, name: str) -> list[int]:
    """The numbers of the first brace list of `name = {...};` (nested braces flattened)."""
    match = re.search(rf"{name}(?:\[[^\]]*\])?\s*=\s*\{{(.*?)\}};", source, re.S)
    assert match, name
    return [int(x) for x in re.findall(r"\d+", match.group(1))]


class StageSwitches(unittest.TestCase):
    def test_every_unit_of_a_stage_is_off_as_it_ships(self) -> None:
        for switch, unit, _name in STAGES:
            self.assertRegex(read(CM7 / f"{unit}.h"), rf"#ifndef {switch}\s+#define {switch} 0", unit)

    def test_the_stages_run_in_the_order_of_the_list_and_only_when_built(self) -> None:
        header = read(CM7 / "Cm7Bringup.h")
        source = read(CM7 / "Cm7Bringup.c")
        indexes = [int(re.search(rf"#define CM7B_STAGE_{name} (\d+)u", header).group(1)) for _s, _u, name in STAGES]
        self.assertEqual(indexes, list(range(4, 12)))
        self.assertIn("#define CM7B_STAGE_FIELD_BUS 12u", header)  # the stage of the field bus is last, so the numbers above do not move
        self.assertIn("#define CM7B_STAGE_COUNT 13u", header)
        for switch, _unit, name in STAGES:
            self.assertRegex(source, rf"#if {switch}\s+stages\[CM7B_STAGE_{name}\]\.run = \w+;\s+#endif", name)
            self.assertIn(f"stages[CM7B_STAGE_{name}].required = 0u;", source, name)
            self.assertIn(f"stages[CM7B_STAGE_{name}].needs = (uint16_t)(1u << CM7B_STAGE_CLOCK);", source, name)

    def test_the_dac_is_never_asked_for_more_than_zero_volts_at_start_up(self) -> None:
        source = read(CM7 / "Cm7Bringup.c")
        body = source[source.index("static int Cm7Bringup_DacRun"):]
        body = body[: body.index("\n}\n")]
        self.assertEqual(re.findall(r"DacOut_SetMillivolts\(([^)]*)\)", body), ["channel, 0u"])
        self.assertLess(body.index("DacOut_Open"), body.index("DacOut_SetMillivolts"))

    def test_the_main_of_the_cm7_calls_the_list_and_none_of_the_units(self) -> None:
        main = read(CM7 / "STM32H757XI_CM7_main.c")
        for _switch, unit, _name in STAGES:
            self.assertNotIn(unit, main, unit)
        self.assertEqual(main.count("Cm7Bringup_Start"), 1)

    def test_the_test_is_in_both_runners_and_in_the_compile_check(self) -> None:
        self.assertTrue((ROOT / "tests/test_cm7_bringup_stages.c").is_file())
        self.assertIn('HostTest("cm7_bringup_stages"', read(ROOT / "tools/host_tests.py"))
        build = read(ROOT / "tools/build_firmware.py")
        self.assertIn('"test_cm7_bringup_stages"', build)
        self.assertIn("cm7_bringup_stages_h757_check_obj", build)


class StartingValues(unittest.TestCase):
    """The values in the list of stages are the starting values of the files in config/; a file that changes has to change them (and the other way round)."""

    source = read(CM7 / "Cm7Bringup.c")

    def test_adc(self) -> None:
        cfg = adc_plan.load_config()["adc"]
        self.assertEqual(numbers(self.source, "CM7B_ADC_CONFIG"), [cfg["vref_mv"], cfg["bits"], cfg["samples"], cfg["timeout_ms"], cfg["sample_code"]])

    def test_dac(self) -> None:
        cfg = dac_plan.load_config()
        self.assertEqual(numbers(self.source, "CM7B_DAC_CONFIG"), [cfg["vref_mv"], cfg["gain_num"], cfg["gain_den"], *cfg["ceiling_mv"]])

    def test_i2c_buses(self) -> None:
        keys = ("kernel_hz", "speed_hz", "rise_ns", "fall_ns", "analog_filter", "digital_filter")
        expected = [cfg[key] for cfg in i2c_plan.load_buses_config().values() for key in keys]
        self.assertEqual(numbers(self.source, "CM7B_I2C_CONFIG"), expected)

    def test_usb_host(self) -> None:
        cfg = usb_host_plan.load_config()
        self.assertEqual(numbers(self.source, "CM7B_USB_CONFIG"), [cfg["host_channels"], cfg["vbus_sensing"], cfg["sof_output"], cfg["irq_priority"]])

    def test_dsi(self) -> None:
        link = dsi_plan.load_config()["link"]
        keys = ("hse_hz", "lanes", "lane_kbps", "tolerance_permille", "bpp", "fps", "width", "height", "hsync", "hbp", "hfp", "vsync", "vbp", "vfp")
        self.assertEqual(numbers(self.source, "CM7B_DSI_CONFIG"), [link[key] for key in keys])

    def test_spi6(self) -> None:
        parser = configparser.ConfigParser(inline_comment_prefixes=None)
        parser.read_string(read(ROOT / "config/tmc_card.cfg"))
        match = re.search(r"TmcCardSpi6Config config = \{(\d+)u, (\d+)u,", self.source)
        self.assertIsNotNone(match)
        self.assertEqual((int(match.group(1)), int(match.group(2))), (int(parser["spi6"]["settle_us"]), int(parser["spi6"]["transfer_timeout_ms"])))


class Documents(unittest.TestCase):
    def test_the_switch_table_says_the_list_starts_each_unit(self) -> None:
        switches = read(ROOT / "docs/FIRMWARE_SWITCHES.md")
        for switch, unit, _name in STAGES:
            line = next((ln for ln in switches.splitlines() if ln.startswith("| `") and f"`{switch}`" in ln.split("|")[1]), "")
            self.assertIn(f"{unit}.c", line, switch)
            self.assertIn("start-up list", line, switch)
            self.assertNotIn("nothing in `main` of the CM7 calls it yet", line, switch)

    def test_the_bench_has_a_row_for_the_stages(self) -> None:
        bench = read(ROOT / "docs/BENCH_TESTS.md")
        self.assertTrue(any(ln.startswith("| 49 |") and "HYDRA_DAC_CM7=1" in ln for ln in bench.splitlines()))


if __name__ == "__main__":
    unittest.main()
