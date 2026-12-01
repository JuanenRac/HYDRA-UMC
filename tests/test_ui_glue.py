# =============================================================================
# HYDRA-UMC - tests/test_ui_glue.py
# Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
# GPL-3.0-or-later - see LICENSE
# =============================================================================
"""Guards of the glue of the display chain (src/mcu_stm32h757/Common/ui_glue.h) and of the binding of the interface library (src/mcu_stm32h757/CM7/UiTask.c): the switch ships
off and the whole unit is inside it, the binding calls no board driver (the board passes them in), the library is never left waiting, both runners and the floors know the tests,
and the switch is written in docs/FIRMWARE_SWITCHES.md with a bench row. The C tests run in tests/test_ui_glue.c and tests/test_ui_task.c."""
import json
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def read(path: str) -> str:
    return (ROOT / path).read_bytes().decode("utf-8").replace("\r\n", "\n")


GLUE = read("src/mcu_stm32h757/Common/ui_glue.h")
TASK_H = read("src/mcu_stm32h757/CM7/UiTask.h")
TASK_C = read("src/mcu_stm32h757/CM7/UiTask.c")


class BindingGuards(unittest.TestCase):
    def test_the_switch_ships_off_and_the_whole_unit_is_inside_it(self):
        self.assertIn("#define HYDRA_UI_TASK 0", TASK_H)
        self.assertTrue(TASK_C.rstrip().endswith("#endif /* HYDRA_UI_TASK */"))
        self.assertEqual(TASK_C.count("#if HYDRA_UI_TASK"), 1)

    def test_the_binding_calls_no_board_driver(self):
        included = set(re.findall(r'#include "([A-Za-z0-9_]+\.h)"', TASK_C + TASK_H + GLUE))
        for header in ("DisplayLtdc.h", "DsiHost.h", "I2cBuses.h", "stm32h7xx_hal.h"):
            self.assertNotIn(header, included)

    def test_the_glue_never_waits_and_never_leaves_the_library_waiting(self):
        self.assertNotIn("while (", GLUE)
        flush = GLUE[GLUE.index("static inline int UiGlue_Flush"): GLUE.index("static inline TouchSample UiGlue_Touch")]
        # every way out except the argument check tells the library: not running, area refused, copy failed, done
        self.assertEqual(flush.count("lib_flush_ready"), flush.count("return ") - 1)

    def test_the_glue_includes_only_the_plans(self):
        includes = sorted(re.findall(r'#include "([a-z0-9_]+\.h)"', GLUE))
        self.assertEqual(includes, ["display_plan.h", "panel_start.h", "touch_gt911.h", "ui_flush_plan.h", "ui_tick_plan.h"])


class RunnersAndDocs(unittest.TestCase):
    def test_the_tests_are_in_both_runners_and_have_floors(self):
        host = read("tools/host_tests.py")
        build = read("tools/build_firmware.py")
        for test in ("tests/test_ui_glue.c", "tests/test_ui_task.c"):
            self.assertIn(test, host)
        for token in ("test_ui_glue", "test_ui_task", "-DHYDRA_UI_TASK=1", "UiTask.c"):
            self.assertIn(token, build)
        floors = json.loads(read("tools/host_coverage_floor.json"))["modules"]
        self.assertEqual(floors["src/mcu_stm32h757/Common/ui_glue.h"], 100)
        self.assertEqual(floors["src/mcu_stm32h757/CM7/UiTask.c"], 100)

    def test_the_switch_is_in_the_list_with_a_bench_row(self):
        switches = read("docs/FIRMWARE_SWITCHES.md")
        row = next(line for line in switches.split("\n") if line.startswith("| `HYDRA_UI_TASK`"))
        number = int(row.rstrip(" |").rsplit("|", 1)[1])
        bench = read("docs/BENCH_TESTS.md")
        self.assertRegex(bench, rf"(?m)^\| {number} \|")


if __name__ == "__main__":
    unittest.main()
