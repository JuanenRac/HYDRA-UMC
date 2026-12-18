# =============================================================================
# HYDRA-UMC - tests/test_ui_runtime_task.py
# Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
# GPL-3.0-or-later - see LICENSE
# =============================================================================
"""Source guards of the task of the interface of the CM7 (CM7/UiRuntimeTask.c): the starting values in the header are the ones of config/ui_runtime_task.cfg and of the [pin] section of
config/ui.cfg, the priority stays below the gateway and equal to the one the scheduling model uses, the switch ships off and the unit is empty while off, the main of the CM7 reaches
it only inside its own switch, the unit does not call a driver, the unit is in both runners and in the compile check, and it is documented as a switch with a bench row that exists.
Evidence: simulator (the C test is tests/test_ui_runtime_task.c)."""
from __future__ import annotations

import configparser
import inspect
import re
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))

import ui_sched_sim  # noqa: E402

CM7 = ROOT / "src/mcu_stm32h757/CM7"


def read(path: Path) -> str:
    return path.read_text(encoding="utf-8")


def define(header: str, name: str) -> int:
    found = re.search(rf"#define {name} (\d+)u", header)
    assert found, name
    return int(found.group(1))


def load(path: str) -> configparser.ConfigParser:
    parser = configparser.ConfigParser()
    parser.read(ROOT / path, encoding="utf-8")
    return parser


class UiRuntimeTaskGuards(unittest.TestCase):
    def test_the_starting_values_are_the_ones_of_the_files(self) -> None:
        header = read(CM7 / "UiRuntimeTask.h")
        task = load("config/ui_runtime_task.cfg")["task"]
        self.assertEqual(define(header, "URT_STEP_MS"), int(task["step_ms"]))
        self.assertEqual(define(header, "URT_TASK_PRIORITY"), int(task["priority"]))
        self.assertEqual(define(header, "URT_TASK_STACK_FACTOR"), int(task["stack_factor"]))
        self.assertEqual(define(header, "URT_PICTURE_BYTES"), int(task["picture_bytes"]))
        pin = load("config/ui.cfg")["pin"]
        self.assertEqual(define(header, "URT_PIN_ITERATIONS"), int(pin["pin_hash_iterations"]))
        self.assertEqual(define(header, "URT_PIN_MIN_DIGITS"), int(pin["pin_min_digits"]))
        self.assertEqual(define(header, "URT_PIN_MAX_DIGITS"), int(pin["pin_max_digits"]))
        budget = load("config/ui.cfg")["budget"]
        self.assertGreaterEqual(int(task["picture_bytes"]), int(budget["camera_thumb_jpeg_bytes"]))

    def test_the_values_of_the_pin_order_are_the_ones_of_its_file(self) -> None:
        header = read(CM7 / "UiRuntimeTask.h")
        order = load("config/pin_order.cfg")["pin_order"]
        self.assertEqual(define(header, "URT_PIN_ORDER_PERIOD_MS"), int(order["poll_period_ms"]))
        self.assertEqual(define(header, "URT_PIN_ORDER_ATTEMPTS"), int(order["result_attempts"]))

    def test_the_priority_is_below_the_gateway_and_the_one_of_the_scheduling_model(self) -> None:
        priority = int(load("config/ui_runtime_task.cfg")["task"]["priority"])
        main = read(CM7 / "STM32H757XI_CM7_main.c")
        gateway = int(re.search(r'vGatewayTask, "gateway", [^;]*tskIDLE_PRIORITY \+ (\d+)', main).group(1))
        self.assertLess(priority, gateway)
        default = inspect.signature(ui_sched_sim.worst_latency_us).parameters["ui_priority"].default
        self.assertEqual(priority, default)

    def test_the_switch_ships_off_and_the_unit_is_empty_while_off(self) -> None:
        self.assertRegex(read(CM7 / "UiRuntimeTask.h"), r"#ifndef HYDRA_UI_RUNTIME_CM7\s+#define HYDRA_UI_RUNTIME_CM7 0")
        source = read(CM7 / "UiRuntimeTask.c")
        self.assertIn("#if HYDRA_UI_RUNTIME_CM7", source)
        self.assertTrue(source.rstrip().endswith("#endif /* HYDRA_UI_RUNTIME_CM7 */"))

    def test_the_main_reaches_it_only_inside_its_own_switch(self) -> None:
        main = read(CM7 / "STM32H757XI_CM7_main.c")
        for call in ("UiRuntimeTask_Init(", "UiRuntimeTask_Step(", "xTaskCreate(vUiRuntimeTask"):
            at = main.index(call)
            self.assertGreater(at, main.rindex("#if HYDRA_UI_RUNTIME_CM7", 0, at), call)
            self.assertGreater(main.index("#endif", at), at, call)
            self.assertEqual(main.count(call), 1, call)
        # the task is only created when it started: a refused start leaves nothing running
        self.assertIn("if (g_ui_runtime_status == (int)URT_OK) xTaskCreate(vUiRuntimeTask", main)

    def test_the_unit_calls_no_driver_and_the_stop_does_not_wait(self) -> None:
        source = read(CM7 / "UiRuntimeTask.c") + read(CM7 / "UiRuntimeTask.h")
        for forbidden in ("HAL_", "stm32h7xx", "FreeRTOS", "vTaskDelay", "xTaskCreate", "malloc", "while (", "for (;;)"):
            self.assertNotIn(forbidden, source, forbidden)
        # the stop request is a flag and a reason: the function that leaves it has no call in it
        leave = re.search(r"static void UiRuntimeTask_LeaveStop\(uint8_t reason\)\n\{\n(.*?)\n\}", read(CM7 / "UiRuntimeTask.c"), re.S)
        self.assertIsNotNone(leave)
        self.assertNotRegex(leave.group(1), r"\w+\(")

    def test_the_stack_side_of_the_stop_never_waits_and_keeps_what_it_cannot_send(self) -> None:
        source = read(CM7 / "UiRuntimeTask.c")
        pump = re.search(r"int UiRuntimeTask_PumpStop\(uint32_t now_ms\)\n\{\n(.*?)\n\}", source, re.S)
        self.assertIsNotNone(pump)
        body = pump.group(1)
        for forbidden in ("while", "for (", "goto", "delay", "Delay", "malloc"):
            self.assertNotIn(forbidden, body, forbidden)
        # a request is cleared from the held slot only on the line that follows the sink taking it
        self.assertLess(body.index("stop_sink"), body.index("g_stop_held = 0;"))
        self.assertIn("g_cfg.stop_sink == NULL", body)
        # the other end: the emitter takes a requested stop at once and never refuses a reason
        link = read(CM7.parent / "Common" / "estop_link.h")
        request = re.search(r"static inline void EstopEmit_RequestTrip\([^)]*\)\n\{\n(.*?)\n\}", link, re.S)
        self.assertIsNotNone(request)
        self.assertIn("ESTOP_REASON_UNSPECIFIED", request.group(1))
        self.assertNotRegex(request.group(1), r"while|for \(|->ops\.")

    def test_the_main_sends_a_stop_only_through_the_emitter(self) -> None:
        # the sink and the pump exist only inside the switch of the stop emitter (HYDRA_ESTOP_CM7): without it the request is kept
        main = read(CM7 / "STM32H757XI_CM7_main.c")
        for text in ("UiRuntimeTask_PumpStop(", "ui.stop_sink = EstopCm7_RequestTrip"):
            self.assertEqual(main.count(text), 1, text)
            at = main.index(text)
            self.assertGreater(at, main.rindex("#if HYDRA_ESTOP_CM7", 0, at), text)
            self.assertGreater(main.index("#endif", at), at, text)

    def test_the_unit_is_in_both_runners_and_the_compile_check(self) -> None:
        host = read(ROOT / "tools/host_tests.py")
        build = read(ROOT / "tools/build_firmware.py")
        self.assertTrue((ROOT / "tests/test_ui_runtime_task.c").is_file())
        self.assertIn('HostTest("ui_runtime_task", "tests/test_ui_runtime_task.c"', host)
        self.assertIn('"test_ui_runtime_task"', build)
        self.assertIn("-DHYDRA_UI_RUNTIME_CM7=1", build)
        self.assertIn("/src/mcu_stm32h757/CM7/UiRuntimeTask.c", build)

    def test_it_is_documented_as_a_switch_with_a_bench_row_that_exists(self) -> None:
        line = next((ln for ln in read(ROOT / "docs/FIRMWARE_SWITCHES.md").splitlines() if ln.startswith("| `HYDRA_UI_RUNTIME_CM7`")), "")
        self.assertIn("UiRuntimeTask.c", line)
        self.assertRegex(line.replace("\r", ""), r"\| 53 \|\s*$")
        bench = [ln for ln in read(ROOT / "docs/BENCH_TESTS.md").splitlines() if ln.startswith("| 53 |")]
        self.assertEqual(len(bench), 1)
        self.assertTrue(bench[0].rstrip().endswith("| not executed |"))


if __name__ == "__main__":
    unittest.main()
