# =============================================================================
# HYDRA-UMC - tests/test_gateway_cm7.py
# Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
# GPL-3.0-or-later - see LICENSE
# =============================================================================
"""Source guards of the gateway task of the CM7 (CM7/GatewayCm7.c): the starting values in the header are the ones of config/host_link.cfg and config/gateway.cfg, the switch ships
off and the unit is empty while off, the main of the CM7 reaches it only inside its own switch (so the default images do not change), the unit is in both runners and in the compile
check, it has a floor of coverage, and it is documented as a switch with a bench row that exists. Evidence: simulator (the C test is tests/test_gateway_cm7.c)."""
from __future__ import annotations

import json
import re
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))

import gateway_cfg as gc  # noqa: E402
import host_link_master as hl  # noqa: E402

CM7 = ROOT / "src/mcu_stm32h757/CM7"


def read(path: Path) -> str:
    return path.read_text(encoding="utf-8")


def define(header: str, name: str) -> int:
    found = re.search(rf"#define {name} (\d+)u", header)
    assert found, name
    return int(found.group(1))


class GatewayCm7Guards(unittest.TestCase):
    def test_the_starting_values_are_the_ones_of_the_files(self) -> None:
        header = read(CM7 / "GatewayCm7.h")
        link = hl.load_config()
        self.assertEqual(define(header, "GWCM7_STACK_TIMEOUT_MS"), gc.load_config()["timeout_ms"])
        self.assertEqual(define(header, "GWCM7_FIELD_TIMEOUT_MS"), gc.load_config()["field_timeout_ms"])
        for name, key in (
            ("GWCM7_HOST_IDLE_INTERVAL_MS", "idle_interval_ms"),
            ("GWCM7_HOST_MIN_GAP_MS", "min_gap_ms"),
            ("GWCM7_HOST_MAX_RETRIES", "max_retries"),
            ("GWCM7_HOST_DOWN_AFTER_FAILURES", "down_after_failures"),
            ("GWCM7_HOST_REQUIRE_SEAL", "require_seal"),
            ("GWCM7_HOST_READY_KNOWN", "ready_known"),
        ):
            self.assertEqual(define(header, name), link[key], name)

    def test_the_switch_ships_off_and_the_unit_is_empty_while_off(self) -> None:
        self.assertRegex(read(CM7 / "GatewayCm7.h"), r"#ifndef HYDRA_GATEWAY_CM7\s+#define HYDRA_GATEWAY_CM7 0")
        source = read(CM7 / "GatewayCm7.c")
        self.assertIn("#if HYDRA_GATEWAY_CM7", source)
        self.assertTrue(source.rstrip().endswith("#endif /* HYDRA_GATEWAY_CM7 */"))
        self.assertIn("#error", source)  # it refuses to build without the host link and the stack binding

    def test_the_main_reaches_it_only_inside_its_own_switch(self) -> None:
        main = read(CM7 / "STM32H757XI_CM7_main.c")
        for call in ("GatewayCm7_Init(", "GatewayCm7_Step(", "xTaskCreate(vGatewayTask"):
            at = main.index(call)
            self.assertGreater(at, main.rindex("#if HYDRA_GATEWAY_CM7", 0, at), call)
            self.assertGreater(main.index("#endif", at), at, call)
        self.assertEqual(main.count("GatewayCm7_Init("), 1)
        # the stop does not go through it: the gateway never names the stop or the zones
        source = read(CM7 / "GatewayCm7.c") + read(CM7 / "GatewayCm7.h")
        self.assertNotRegex(source.lower().replace("the emergency stop and the heartbeat of the safety zones do not travel here", ""), r"estop|e-stop|zones_frame")

    def test_the_unit_is_in_both_runners_the_compile_check_and_the_floors(self) -> None:
        host = read(ROOT / "tools/host_tests.py")
        build = read(ROOT / "tools/build_firmware.py")
        self.assertTrue((ROOT / "tests/test_gateway_cm7.c").is_file())
        self.assertIn('HostTest("gateway_cm7"', host)
        self.assertIn('"test_gateway_cm7"', build)
        self.assertIn("/src/mcu_stm32h757/CM7/GatewayCm7.c", build)
        self.assertIn('HostTest("gateway_cm7", "tests/test_gateway_cm7.c"', host)
        self.assertIn("-DHYDRA_GATEWAY_FDCAN2=1", build)
        floors = json.loads(read(ROOT / "tools/host_coverage_floor.json"))["modules"]
        self.assertEqual(floors["src/mcu_stm32h757/CM7/GatewayCm7.c"], 100)

    def test_it_is_documented_as_a_switch_with_a_bench_row_that_exists(self) -> None:
        line = next((ln for ln in read(ROOT / "docs/FIRMWARE_SWITCHES.md").splitlines() if ln.startswith("| `HYDRA_GATEWAY_CM7`")), "")
        self.assertIn("GatewayCm7.c", line)
        self.assertRegex(line.replace("\r", ""), r"\| 48 \|\s*$")
        bench = [ln for ln in read(ROOT / "docs/BENCH_TESTS.md").splitlines() if ln.startswith("| 48 |")]
        self.assertEqual(len(bench), 1)
        self.assertTrue(bench[0].rstrip().endswith("| not executed |"))


if __name__ == "__main__":
    unittest.main()
