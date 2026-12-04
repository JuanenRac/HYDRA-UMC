# =============================================================================
# HYDRA-UMC Firmware - tests/test_cm7_bringup.py
# Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
# GPL-3.0-or-later - see LICENSE
# =============================================================================
"""The units of the start-up of the CM7 (RccCm7, SdramFmc and the list of stages Cm7Bringup) are off as they ship, are in the two runners of the host tests and in the compile
check of the firmware build, are documented as switches with a row of the bench, and are not called from the main of the CM7, so the default images do not change. The C tests
themselves run in tests/test_rcc_cm7.c, tests/test_sdram_fmc.c, tests/test_cm7_bringup.c and tests/test_cm7_bringup_start.c."""
from __future__ import annotations

import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
CM7 = ROOT / "src/mcu_stm32h757/CM7"
UNITS = (
    ("HYDRA_RCC_CM7", "RccCm7", 42),
    ("HYDRA_SDRAM_FMC", "SdramFmc", 43),
    ("HYDRA_CM7_BRINGUP", "Cm7Bringup", 44),
)


def read(path: Path) -> str:
    return path.read_text(encoding="utf-8")


class Cm7BringupUnits(unittest.TestCase):
    def test_every_unit_is_off_as_it_ships_and_empty_while_off(self) -> None:
        for switch, unit, _row in UNITS:
            header = read(CM7 / f"{unit}.h")
            self.assertRegex(header, rf"#ifndef {switch}\s+#define {switch} 0", unit)
            source = read(CM7 / f"{unit}.c")
            self.assertIn(f"#if {switch}", source, unit)
            self.assertTrue(source.rstrip().endswith(f"#endif /* {switch} */"), unit)

    def test_the_main_of_the_cm7_does_not_call_them(self) -> None:
        main = read(CM7 / "STM32H757XI_CM7_main.c")
        for _switch, unit, _row in UNITS:
            if unit != "Cm7Bringup":
                self.assertNotIn(unit, main, unit)
        # the list of stages is called only inside its own switch (the include is an empty unit while the switch is off)
        call = main.index("Cm7Bringup_Start")
        self.assertGreater(call, main.rindex("#if HYDRA_CM7_BRINGUP", 0, call))
        self.assertGreater(main.index("#endif", call), call)
        self.assertEqual(main.count("Cm7Bringup_Start"), 1)

    def test_the_switches_are_documented_with_a_bench_row_that_exists(self) -> None:
        switches = read(ROOT / "docs/FIRMWARE_SWITCHES.md")
        bench = read(ROOT / "docs/BENCH_TESTS.md")
        for switch, unit, row in UNITS:
            line = next((ln for ln in switches.splitlines() if ln.startswith(f"| `{switch}`")), "")
            self.assertIn(f"{unit}.c", line, switch)
            self.assertTrue(re.search(rf"\| {row} \|\s*$", line.replace("\r", "")), f"{switch}: bench row {row}")
            self.assertTrue(any(ln.startswith(f"| {row} |") for ln in bench.splitlines()), f"bench row {row}")

    def test_the_units_are_in_both_runners_and_in_the_compile_check(self) -> None:
        host_tests = read(ROOT / "tools/host_tests.py")
        build = read(ROOT / "tools/build_firmware.py")
        for test in ("rcc_cm7", "sdram_fmc", "cm7_bringup", "cm7_bringup_start"):
            self.assertTrue((ROOT / f"tests/test_{test}.c").is_file(), test)
            self.assertIn(f'HostTest("{test}"', host_tests, test)
            self.assertIn(f'"test_{test}"', build, test)
        for source in ("RccCm7.c", "SdramFmc.c", "Cm7Bringup.c"):
            self.assertIn(f"/src/mcu_stm32h757/CM7/{source}", build, source)

    def test_the_units_that_touch_registers_refuse_to_build_for_another_platform(self) -> None:
        for unit in ("RccCm7", "SdramFmc"):
            self.assertIn("#error", read(CM7 / f"{unit}.c") + read(CM7 / f"{unit}.h"), unit)


if __name__ == "__main__":
    unittest.main()
