# =============================================================================
# HYDRA-UMC - tests/test_estop_cm7.py
# Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
# GPL-3.0-or-later - see LICENSE
# =============================================================================
"""Source guards of the stop emitter of the CM7 (CM7/EstopCm7.c): it ships off and empty, the pin of the line has no default, it runs above the gateway and the task of the interface,
the two frame types the gateway keeps for it are the ones of the link, and it is in both runners, in the compile check and documented. The C test is tests/test_estop_cm7.c.
Evidence: simulator."""
from __future__ import annotations

import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
H7 = ROOT / "src/mcu_stm32h757"
CM7 = H7 / "CM7"


def read(path: Path) -> str:
    return path.read_text(encoding="utf-8")


class EstopCm7Guards(unittest.TestCase):
    def test_the_switch_ships_off_and_the_unit_is_empty_while_off(self) -> None:
        header = read(CM7 / "EstopCm7.h")
        self.assertRegex(header, r"#ifndef HYDRA_ESTOP_CM7\s+#define HYDRA_ESTOP_CM7 0")
        source = read(CM7 / "EstopCm7.c")
        self.assertIn("#if HYDRA_ESTOP_CM7", source)
        self.assertTrue(source.rstrip().endswith("#endif /* HYDRA_ESTOP_CM7 */"))

    def test_the_pin_of_the_line_has_no_default(self) -> None:
        header = read(CM7 / "EstopCm7.h")
        self.assertIn("#error", header)
        self.assertNotRegex(header, r"#define HYDRA_ESTOP_LINE_CM7_(PORT|PIN|CLOCK_ENABLE)")

    def test_the_emitter_runs_above_every_other_task(self) -> None:
        main = read(CM7 / "STM32H757XI_CM7_main.c")
        estop = int(re.search(r'vEstopTask, "estop", [^;]*tskIDLE_PRIORITY \+ (\d+)', main).group(1))
        gateway = int(re.search(r'vGatewayTask, "gateway", [^;]*tskIDLE_PRIORITY \+ (\d+)', main).group(1))
        self.assertGreater(estop, gateway)
        highest = int(re.search(r"#define configMAX_PRIORITIES\s+\((\d+)\)", read(CM7 / "FreeRTOSConfig.h")).group(1))
        self.assertLess(estop, highest)

    def test_the_main_starts_it_only_inside_its_own_switch(self) -> None:
        main = read(CM7 / "STM32H757XI_CM7_main.c")
        for text in ("EstopCm7_Init(", "EstopCm7_Step(", "xTaskCreate(vEstopTask"):
            self.assertEqual(main.count(text), 1, text)
            at = main.index(text)
            self.assertGreater(at, main.rindex("#if HYDRA_ESTOP_CM7", 0, at), text)

    def test_the_question_about_the_stop_is_the_same_number_in_both_places(self) -> None:
        link = read(H7 / "Common/estop_link.h")
        gateway = read(H7 / "Common/gateway_dispatch.h")
        for ours, theirs in (("GW_STOP_QUERY_TYPE", "ESTOPLINK_CMD_QUERY"), ("GW_STOP_REPLY_TYPE", "ESTOPLINK_CMD_REPLY")):
            self.assertEqual(re.search(rf"#define {ours} (0x[0-9A-F]+)u", gateway).group(1), re.search(rf"#define {theirs} (0x[0-9A-F]+)u", link).group(1))

    def test_it_is_in_both_runners_and_documented(self) -> None:
        self.assertIn('HostTest("estop_cm7", "tests/test_estop_cm7.c"', read(ROOT / "tools/host_tests.py"))
        build = read(ROOT / "tools/build_firmware.py")
        self.assertIn('"test_estop_cm7"', build)
        self.assertIn("CM7/EstopCm7.c", build)
        self.assertIn("`HYDRA_ESTOP_CM7`", read(ROOT / "docs/FIRMWARE_SWITCHES.md"))


if __name__ == "__main__":
    unittest.main()
