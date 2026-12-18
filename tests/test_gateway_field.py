# =============================================================================
# HYDRA-UMC - tests/test_gateway_field.py
# Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
# GPL-3.0-or-later - see LICENSE
# =============================================================================
"""Source guards of the field tier of the gateway of the H757 board (Common/gateway_field.h, the FDCAN2 binding CM7/GatewayFdcan2.c and the field-bus stage of the start-up list): the
stop family never travels through it, the identifier scheme and the limits are the ones the relay of the G474 uses, the switches ship off and are documented, the stage and the main of
the CM7 reach it only inside their own switches, and every source is in both runners with a floor of coverage. Evidence: simulator (the C tests are tests/test_gateway_field.c,
tests/test_gateway_fdcan2.c, tests/test_cm7_bringup_field.c and tests/test_gateway_cm7.c)."""
from __future__ import annotations

import json
import re
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))

import fdcan_plan as fp  # noqa: E402
import gateway_cfg as gc  # noqa: E402

H757 = ROOT / "src/mcu_stm32h757"
FIELD = (H757 / "Common/gateway_field.h").read_text(encoding="utf-8")
DISPATCH = (H757 / "Common/gateway_dispatch.h").read_text(encoding="utf-8")
BINDING = (H757 / "CM7/GatewayFdcan2.c").read_text(encoding="utf-8")
BINDING_H = (H757 / "CM7/GatewayFdcan2.h").read_text(encoding="utf-8")
BRINGUP = (H757 / "CM7/Cm7Bringup.c").read_text(encoding="utf-8")
BRINGUP_H = (H757 / "CM7/Cm7Bringup.h").read_text(encoding="utf-8")
MAIN = (H757 / "CM7/STM32H757XI_CM7_main.c").read_text(encoding="utf-8")
RELAY = (ROOT / "src/mcu_stm32g474/relay_send_reassembly.h").read_text(encoding="utf-8")


def define(text: str, name: str) -> int:
    found = re.search(rf"#define {name}\s+(0x[0-9A-Fa-f]+|\d+)", text)
    assert found, name
    return int(found.group(1), 0)


class StopFamily(unittest.TestCase):
    def test_the_refused_identifiers_cover_the_stop_family_of_the_relay(self) -> None:
        relay = [define(RELAY, name) for name in ("RELAY_SEND_ESTOP_CAN_ID", "RELAY_SEND_ANNOUNCE_CAN_ID", "RELAY_SEND_RESERVED_CAN_ID", "RELAY_SEND_ZONES_CAN_ID")]
        self.assertEqual(sorted(relay), [1, 2, 3, 4])
        limit = define(FIELD, "GFD_STOP_FAMILY_MAX")
        self.assertEqual(limit, max(relay))  # 0x000 to the last of the family: the highest priority identifier is closed too

    def test_the_check_is_before_anything_is_queued_and_also_on_what_comes_in(self) -> None:
        exchange = FIELD[FIELD.index("static inline int GatewayField_Exchange"):]
        self.assertLess(exchange.index("GFD_STOP_FAMILY_MAX"), exchange.index("ops.tx("))
        self.assertGreater(exchange.rindex("GFD_STOP_FAMILY_MAX"), exchange.index("ops.rx("))

    def test_the_gateway_never_names_a_way_to_send_the_stop(self) -> None:
        for name, text in (("field", FIELD), ("binding", BINDING)):
            self.assertNotRegex(text, r"ESTOP_CAN_ID|ESTOP_KIND", name)


class Scheme(unittest.TestCase):
    def test_identifier_scheme_and_limits(self) -> None:
        self.assertEqual(define(FIELD, "GFD_ID_MAX"), 0x7FF)
        self.assertEqual(define(FIELD, "GFD_SLOT_MAX"), 7)
        self.assertEqual(define(FIELD, "GFD_WINDOW"), 0x40)
        self.assertEqual(define(RELAY, "RELAY_SEND_MAX_CAN_ID"), 0x7FF)
        self.assertEqual(define(FIELD, "GFD_TIMEOUT_MIN_MS"), gc.TIMEOUT_MIN_MS)
        self.assertEqual(define(FIELD, "GFD_TIMEOUT_MAX_MS"), gc.TIMEOUT_MAX_MS)
        self.assertEqual(define(DISPATCH, "GW_TARGET_FIELD"), 3)

    def test_the_tier_is_optional_in_the_dispatch(self) -> None:
        self.assertIn("tier == GW_TARGET_FIELD && g->ops.field != NULL", DISPATCH)
        self.assertNotIn("!ops->field", DISPATCH)  # Gateway_Init does not require it

    def test_the_wait_is_bounded_by_the_clock(self) -> None:
        self.assertIn("< f->timeout_ms", FIELD)
        self.assertIn("now_ms", FIELD)


class Switches(unittest.TestCase):
    def test_the_binding_ships_off_and_the_whole_unit_is_inside_it(self) -> None:
        self.assertRegex(BINDING_H, r"#ifndef HYDRA_GATEWAY_FDCAN2\s+#define HYDRA_GATEWAY_FDCAN2 0")
        self.assertTrue(BINDING.rstrip().endswith("#endif /* HYDRA_GATEWAY_FDCAN2 */"))
        self.assertEqual(BINDING.count("#if HYDRA_GATEWAY_FDCAN2"), 1)

    def test_the_binding_never_starts_the_peripheral(self) -> None:
        for call in ("HAL_FDCAN_Init", "HAL_FDCAN_Start", "HAL_FDCAN_ConfigFilter", "HAL_FDCAN_ConfigGlobalFilter"):
            self.assertNotIn(call, BINDING)

    def test_the_stage_ships_off_and_needs_the_start_of_fdcan1(self) -> None:
        self.assertRegex(BRINGUP_H, r"#ifndef HYDRA_FDCAN2_START\s+#define HYDRA_FDCAN2_START 0")
        self.assertRegex(BRINGUP, r"#if HYDRA_FDCAN2_START\s+#if !HYDRA_FDCAN1_START\s+#error")
        self.assertRegex(BRINGUP, r"#if HYDRA_FDCAN2_START\s+stages\[CM7B_STAGE_FIELD_BUS\]\.run = Cm7Bringup_FieldBusRun;\s+#endif")
        self.assertIn("stages[CM7B_STAGE_FIELD_BUS].required = 0u;", BRINGUP)  # optional: the stack bus and the stop do not depend on it
        self.assertIn("stages[CM7B_STAGE_FIELD_BUS].needs = (uint16_t)(1u << CM7B_STAGE_CLOCK);", BRINGUP)

    def test_the_main_reaches_the_field_bus_only_inside_its_switches(self) -> None:
        at = MAIN.index("Cm7Bringup_FieldBus()")
        self.assertGreater(at, MAIN.rindex("#if HYDRA_GATEWAY_CM7 && HYDRA_FDCAN2_START", 0, at))
        self.assertEqual(MAIN.count("Cm7Bringup_FieldBus()"), 1)


class StartingValues(unittest.TestCase):
    def test_the_stage_uses_the_pins_and_the_filter_of_the_files(self) -> None:
        self.assertIn("pins.Pin = GPIO_PIN_12 | GPIO_PIN_13;", BRINGUP)
        self.assertIn("pins.Alternate = GPIO_AF9_FDCAN2;", BRINGUP)
        cfg = fp.load_field_config()
        self.assertEqual(define(BRINGUP, "CM7B_FIELD_FILTER_ID"), cfg["filter_id"])
        self.assertEqual(define(BRINGUP, "CM7B_FIELD_FILTER_MASK"), cfg["filter_mask"])

    def test_the_time_out_comes_from_the_file(self) -> None:
        self.assertEqual(define((H757 / "CM7/GatewayCm7.h").read_text(encoding="utf-8"), "GWCM7_FIELD_TIMEOUT_MS"), gc.load_config()["field_timeout_ms"])


class Runners(unittest.TestCase):
    def test_every_source_is_in_both_runners_and_has_a_floor(self) -> None:
        host = (ROOT / "tools/host_tests.py").read_text(encoding="utf-8")
        build = (ROOT / "tools/build_firmware.py").read_text(encoding="utf-8")
        for name in ("gateway_field", "gateway_fdcan2", "cm7_bringup_field"):
            self.assertTrue((ROOT / f"tests/test_{name}.c").is_file(), name)
            self.assertIn(f'HostTest("{name}"', host)
            self.assertIn(f'"test_{name}"', build)
        for check in ("cm7_gateway_fdcan2_h757_check_obj", "cm7_gateway_cm7_field_h757_check_obj", "cm7_field_bus_stage_h757_check_obj"):
            self.assertIn(check, build)
        floors = json.loads((ROOT / "tools/host_coverage_floor.json").read_text(encoding="utf-8"))["modules"]
        self.assertEqual(floors["src/mcu_stm32h757/Common/gateway_field.h"], 100)
        self.assertEqual(floors["src/mcu_stm32h757/CM7/GatewayFdcan2.c"], 100)


class Documents(unittest.TestCase):
    def test_the_switches_are_in_the_table_with_a_bench_row_that_exists(self) -> None:
        switches = (ROOT / "docs/FIRMWARE_SWITCHES.md").read_text(encoding="utf-8")
        bench = (ROOT / "docs/BENCH_TESTS.md").read_text(encoding="utf-8")
        for switch, source in (("HYDRA_GATEWAY_FDCAN2", "GatewayFdcan2.c"), ("HYDRA_FDCAN2_START", "Cm7Bringup.c")):
            line = next((ln for ln in switches.splitlines() if ln.startswith(f"| `{switch}`")), "")
            self.assertIn(source, line, switch)
            self.assertIn("| 50 |", line, switch)
        rows = [ln for ln in bench.splitlines() if ln.startswith("| 50 |")]
        self.assertEqual(len(rows), 1)
        self.assertTrue(rows[0].rstrip().endswith("| not executed |"))

    def test_the_link_document_says_what_the_field_tier_does(self) -> None:
        text = (ROOT / "docs/HOST_LINK_MASTER.md").read_text(encoding="utf-8")
        self.assertNotIn("The gateway does not route anything to it yet", text)
        self.assertIn("gateway_field.h", text)
        self.assertIn("HYDRA_GATEWAY_FDCAN2", text)


if __name__ == "__main__":
    unittest.main()
