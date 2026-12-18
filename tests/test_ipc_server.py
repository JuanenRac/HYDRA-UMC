# =============================================================================
# HYDRA-UMC - tests/test_ipc_server.py
# Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
# GPL-3.0-or-later - see LICENSE
# =============================================================================
"""Source guards of the CM4 as the backend of the mailbox of the H757 board (Common/ipc_server.h, Common/estop_link.h, CM4/IpcServer.c and the main of the CM4): the frame types of
the stop link stay out of the way of the other frames, the freshness of the answer runs out before the boards give up on the heartbeat, the stop frames come only from the machinery of
estop_brain.h, the switch ships off and the CM4 starts no bus inside it, the pin of the line has no default, and every source is in both runners with a floor of coverage and in the
documents. Evidence: simulator (the C tests are tests/test_ipc_server.c and tests/test_estop_link.c)."""
from __future__ import annotations

import json
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
H757 = ROOT / "src/mcu_stm32h757"


def read(path: Path) -> str:
    return path.read_text(encoding="utf-8")


SERVER = read(H757 / "Common/ipc_server.h")
LINK = read(H757 / "Common/estop_link.h")
SHELL_H = read(H757 / "CM4/IpcServer.h")
SHELL = read(H757 / "CM4/IpcServer.c")
MAIN = read(H757 / "CM4/STM32H757XI_CM4_main.c")
DISPATCH = read(H757 / "Common/gateway_dispatch.h")
ESTOP_CAN = read(ROOT / "docs/ESTOP_CAN.md")


def define(text: str, name: str) -> int:
    found = re.search(rf"#define {name}\s+(0x[0-9A-Fa-f]+|\d+)u?\b", text)
    assert found, name
    return int(found.group(1), 0)


class Wire(unittest.TestCase):
    def test_the_refusal_is_the_one_the_gateway_gives(self) -> None:
        self.assertEqual(define(SERVER, "IPCSRV_FRAME_STATUS"), define(DISPATCH, "GW_FRAME_STATUS"))
        self.assertEqual(define(SERVER, "IPCSRV_STATUS_ERROR"), define(DISPATCH, "GW_STATUS_ERROR"))

    def test_the_frame_types_of_the_stop_link_are_free(self) -> None:
        numbers = {define(LINK, name) for name in ("ESTOPLINK_CMD_QUERY", "ESTOPLINK_CMD_REPLY", "ESTOPLINK_CMD_TRIP", "ESTOPLINK_CMD_RELEASE")}
        self.assertEqual(numbers, {0x30, 0x31, 0x32, 0x33})
        taken: set[int] = set()
        for path in (H757 / "CM4/boot").glob("*.h"):
            taken.update(int(n, 0) for n in re.findall(r"#define (?:OFS|FRAME|CMD)_[A-Z0-9_]+\s+(0x[0-9A-Fa-f]+)", read(path)))
        self.assertFalse(numbers & taken, sorted(numbers & taken))
        for name in ("GW_FRAME_STATUS", "GW_STATUS_ERROR"):
            self.assertNotIn(define(DISPATCH, name), numbers)

    def test_the_freshness_runs_out_before_the_boards_time_out(self) -> None:
        alive = define((H757 / "CM4/estop_can.h").read_text(encoding="utf-8"), "ESTOP_ALIVE_TIMEOUT_MS")
        self.assertLess(define(LINK, "ESTOPLINK_STALE_MS_MAX"), alive)
        self.assertLessEqual(define(LINK, "ESTOPLINK_STALE_MS_DEFAULT"), define(LINK, "ESTOPLINK_STALE_MS_MAX"))
        self.assertLessEqual(define(LINK, "ESTOPLINK_POLL_MS_DEFAULT"), define(LINK, "ESTOPLINK_STALE_MS_DEFAULT"))
        self.assertIn("_Static_assert(ESTOPLINK_STALE_MS_MAX < ESTOP_ALIVE_TIMEOUT_MS", LINK)


class Fail_closed(unittest.TestCase):
    def test_the_stop_frames_come_only_from_the_machinery_of_the_brain(self) -> None:
        self.assertNotIn("Estop_Encode(", LINK)  # no frame of the stop is built here: EstopBrain_Tick builds every one
        self.assertIn("EstopBrain_Tick(&e->brain", LINK)
        self.assertNotIn("brain.tripped = 0", LINK)  # the only way out of a stop is the release of estop_brain.h
        self.assertNotIn("->tripped = 0", LINK.replace("s->tripped = 0u;", ""))  # the source ends its stop only when the CM7 reports the stack running

    def test_the_decision_needs_every_condition(self) -> None:
        self.assertRegex(LINK, r"e->permit = \(uint8_t\)\(fresh && e->last\.permit && line\);")
        self.assertIn("EstopBrain_Trip(&e->brain, now_ms, reason);", LINK)
        self.assertIn("(uint32_t)(now_ms - e->last_good_ms) <= e->stale_ms", LINK)

    def test_no_hal_in_the_headers_of_the_logic(self) -> None:
        for name, text in (("ipc_server", SERVER), ("estop_link", LINK)):
            self.assertNotIn("stm32h7xx_hal", text, name)
            self.assertNotRegex(text, r"HAL_[A-Z]", name)

    def test_the_server_answers_what_it_refuses(self) -> None:
        self.assertIn("IpcServer_AnswerError_(s);", SERVER)
        self.assertGreaterEqual(SERVER.count("on_fault"), 3)


class Switch(unittest.TestCase):
    def test_the_switch_ships_off_and_the_whole_unit_is_inside_it(self) -> None:
        self.assertRegex(SHELL_H, r"#ifndef HYDRA_CM4_MAILBOX_SERVER\s+#define HYDRA_CM4_MAILBOX_SERVER 0")
        self.assertTrue(SHELL.rstrip().endswith("#endif /* HYDRA_CM4_MAILBOX_SERVER */"))
        self.assertEqual(SHELL.count("#if HYDRA_CM4_MAILBOX_SERVER"), 1)

    def test_the_pin_of_the_line_has_no_default(self) -> None:
        for name in ("HYDRA_ESTOP_LINE_CM4_PORT", "HYDRA_ESTOP_LINE_CM4_PIN", "HYDRA_ESTOP_LINE_CM4_CLOCK_ENABLE"):
            self.assertRegex(SHELL, rf"defined\({name}\)")
            self.assertNotRegex(SHELL + SHELL_H, rf"#define {name}\b")
        self.assertIn("#error", SHELL)

    def test_the_unit_refuses_a_profile_where_the_cm4_owns_the_buses(self) -> None:
        self.assertIn("HYDRA_OWNER_HOST_SPI == HYDRA_OWNER_CM7 && HYDRA_OWNER_FDCAN1 == HYDRA_OWNER_CM7 && HYDRA_OWNER_I2C4 == HYDRA_OWNER_CM7", SHELL)
        self.assertIn("IPC_BACKEND_CORE == HYDRA_OWNER_CM4", SHELL)

    def test_the_line_is_low_unless_the_server_runs_and_running_is_permitted(self) -> None:
        self.assertIn("GPIO_PIN_RESET); /* low = stopped */", SHELL)
        self.assertIn("(g_ready && EstopSource_Permit(&g_source)) ? GPIO_PIN_SET : GPIO_PIN_RESET", SHELL)

    def test_the_main_starts_no_bus_inside_the_switch(self) -> None:
        self.assertRegex(MAIN, r"#if HYDRA_CM4_MAILBOX_SERVER && HYDRA_SPI_APP\s+#error")
        # the STACK A task (FDCAN1, the SPI service, the stop poll) is the other branch of the switch
        branch = re.search(r"static void vIpcServerTask.*?#else(.*?)#endif /\* HYDRA_CM4_MAILBOX_SERVER \*/", MAIN, re.S)
        assert branch
        for call in ("KinematicBrainCan_Init()", "SpiApp_Start()", "KinematicBrainCan_EstopPoll()", "vStackATask"):
            self.assertIn(call, branch.group(1), call)
        outside = MAIN.replace(branch.group(1), "")
        for call in ("KinematicBrainCan_Init()", "SpiApp_Start()", "KinematicBrainCan_EstopPoll()"):
            self.assertNotIn(call, outside, call)
        self.assertRegex(MAIN, r"#if HYDRA_CM4_MAILBOX_SERVER\s+xTaskCreate\(vIpcServerTask[^\n]*\n#else\s+xTaskCreate\(vStackATask")
        self.assertRegex(MAIN, r"#if HYDRA_CM4_MAILBOX_SERVER\s+#include \"ipc_hal.h\"[^\n]*\nIWDG_HandleTypeDef hiwdg;\s+#else\s+static IWDG_HandleTypeDef hiwdg;")


class Runners(unittest.TestCase):
    def test_every_source_is_in_both_runners_and_has_a_floor(self) -> None:
        host = read(ROOT / "tools/host_tests.py")
        build = read(ROOT / "tools/build_firmware.py")
        for name in ("ipc_server", "estop_link"):
            self.assertTrue((ROOT / f"tests/test_{name}.c").is_file(), name)
            self.assertIn(f'HostTest("{name}"', host)
            self.assertIn(f'"test_{name}"', build)
        self.assertIn("IpcServer.c", build)
        self.assertIn("-DHYDRA_CM4_MAILBOX_SERVER=1", build)
        floors = json.loads(read(ROOT / "tools/host_coverage_floor.json"))["modules"]
        self.assertEqual(floors["src/mcu_stm32h757/Common/ipc_server.h"], 100)
        self.assertGreaterEqual(floors["src/mcu_stm32h757/Common/estop_link.h"], 90)


class Documents(unittest.TestCase):
    def test_the_switch_is_in_the_table_with_a_bench_row_that_exists(self) -> None:
        switches = read(ROOT / "docs/FIRMWARE_SWITCHES.md")
        bench = read(ROOT / "docs/BENCH_TESTS.md")
        line = next((ln for ln in switches.splitlines() if ln.startswith("| `HYDRA_CM4_MAILBOX_SERVER`")), "")
        self.assertIn("IpcServer.c", line)
        self.assertIn("| 51 |", line)
        rows = [ln for ln in bench.splitlines() if ln.startswith("| 51 |")]
        self.assertEqual(len(rows), 1)
        self.assertTrue(rows[0].rstrip().endswith("| not executed |"))

    def test_the_stop_page_says_who_sends_the_frames(self) -> None:
        self.assertIn("estop_link.h", ESTOP_CAN)
        self.assertIn("HYDRA_CM4_MAILBOX_SERVER", ESTOP_CAN)
        for number in ("`0x30`", "`0x31`", "`0x32`", "`0x33`"):
            self.assertIn(number, ESTOP_CAN)
        self.assertIn(f"{define(LINK, 'ESTOPLINK_POLL_MS_DEFAULT')} ms", ESTOP_CAN)
        self.assertIn(f"{define(LINK, 'ESTOPLINK_STALE_MS_DEFAULT')} ms", ESTOP_CAN)


if __name__ == "__main__":
    unittest.main()
