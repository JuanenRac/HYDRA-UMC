# =============================================================================
# HYDRA-UMC - tests/test_pin_hash.py
# Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
# GPL-3.0-or-later - see LICENSE
# =============================================================================
"""The hash peripheral behind the PIN check and the bench of its cost: config/pin_hash.cfg, its reader (tools/pin_hash_cfg.py) and its C twin (src/mcu_stm32h757/Common/pin_hash_cfg.h) say the
same numbers; the hook of ui_pin.c is compiled only with its macro, so the code of the store is what it always was; the cost tool names the number to divide the bench by; both parts ship
off; and the C tests are registered in both runners. The sequence of the peripheral and the registers are run by tests/test_hash_hmac.c, test_hash_cm7.c, test_ui_pin_hw_hmac.c and
test_pin_bench_cm7.c. Evidence: simulator."""
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))

import pin_hash_cfg as phc  # noqa: E402
import ui_pin_cost  # noqa: E402

HEADER = (ROOT / "src/mcu_stm32h757/Common/pin_hash_cfg.h").read_text(encoding="utf-8")
PIN_C = (ROOT / "src/ui_h757/core/ui_pin.c").read_text(encoding="utf-8")


def define(name: str) -> int:
    match = re.search(rf"#define {name} (\d+)U", HEADER)
    assert match, name
    return int(match.group(1))


class TheFileAndTheHeader(unittest.TestCase):
    def test_the_file_is_the_starting_values_of_the_header(self):
        cfg = phc.load()
        self.assertEqual(cfg["spin_limit"], define("PHC_SPIN_LIMIT"))
        self.assertEqual(cfg["bench_iterations"], define("PHC_BENCH_ITERATIONS"))
        self.assertEqual(phc.SPIN_LIMIT_MAX, define("PHC_SPIN_LIMIT_MAX"))
        self.assertEqual(phc.BENCH_ITERATIONS_MAX, define("PHC_BENCH_ITERATIONS_MAX"))
        self.assertEqual(phc.problems(cfg), [])

    def test_every_bad_set_is_refused(self):
        good = phc.load()
        for change, word in (
            ({"spin_limit": 0}, "spin_limit"),
            ({"spin_limit": phc.SPIN_LIMIT_MAX + 1}, "spin_limit"),
            ({"bench_iterations": 0}, "iterations"),
            ({"bench_iterations": phc.BENCH_ITERATIONS_MAX + 1}, "iterations"),
        ):
            found = phc.problems({**good, **change})
            self.assertEqual(len(found), 1, change)
            self.assertIn(word, found[0])
        for change in ({"spin_limit": 1}, {"spin_limit": phc.SPIN_LIMIT_MAX}, {"bench_iterations": 1}, {"bench_iterations": phc.BENCH_ITERATIONS_MAX}):
            self.assertEqual(phc.problems({**good, **change}), [], change)

    def test_the_reader_takes_the_numbers_from_the_file(self):
        base = (ROOT / "config/pin_hash.cfg").read_text(encoding="utf-8")
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "pin_hash.cfg"
            path.write_text(base.replace("spin_limit = 100000", "spin_limit = 7").replace("iterations = 1000", "iterations = 9"), encoding="utf-8")
            self.assertEqual(phc.load(path), {"spin_limit": 7, "bench_iterations": 9})


class TheHookIsOptional(unittest.TestCase):
    def test_the_hook_is_compiled_only_with_its_macro_and_the_key_fields_with_it(self):
        self.assertEqual(PIN_C.count("#ifdef UI_PIN_HW_HMAC"), 4)
        self.assertNotIn("#define UI_PIN_HW_HMAC", PIN_C)
        # the software path is still there, after the hook, for every call that the peripheral does not take
        finish = PIN_C.split("static void hmac_finish", 1)[1].split("void ui_pbkdf2_sha256", 1)[0]
        self.assertLess(finish.index("ui_pin_hw_hmac_sha256"), finish.index("sha256_update(&inner, message, length)"))
        self.assertIn("== 0) return;", finish)

    def test_both_parts_ship_off(self):
        for header, name in (("CM7/HashCm7.h", "HYDRA_PIN_HASH_CM7"), ("CM7/PinBenchCm7.h", "HYDRA_PIN_BENCH_CM7")):
            text = (ROOT / "src/mcu_stm32h757" / header).read_text(encoding="utf-8")
            self.assertRegex(text, rf"#ifndef {name}\n#define {name} 0\n#endif")
        for source, name in (("CM7/HashCm7.c", "HYDRA_PIN_HASH_CM7"), ("CM7/PinBenchCm7.c", "HYDRA_PIN_BENCH_CM7")):
            text = (ROOT / "src/mcu_stm32h757" / source).read_text(encoding="utf-8")
            self.assertIn(f"#if {name}", text)
            self.assertTrue(text.rstrip().endswith(f"#endif /* {name} */"))


class TheCostTool(unittest.TestCase):
    def test_the_hardware_hmac_is_four_compressions_per_iteration(self):
        self.assertEqual(ui_pin_cost.hardware_compressions(1000), 4000)
        self.assertEqual(ui_pin_cost.hardware_compressions(1), 4)

    def test_the_bench_report_names_the_divisors_of_the_iterations_of_the_file(self):
        iterations = phc.load()["bench_iterations"]
        text = "\n".join(ui_pin_cost.bench_report())
        self.assertIn(str(iterations), text)
        self.assertIn(str(ui_pin_cost.compressions(iterations)), text)
        self.assertIn(str(ui_pin_cost.hardware_compressions(iterations)), text)
        self.assertIn("pin_cycles_per_block", text)
        self.assertIn("pin_hw_cycles_per_block", text)

    def test_the_command_line_prints_it_and_exits_clean(self):
        done = subprocess.run([sys.executable, str(ROOT / "tools/ui_pin_cost.py"), "--bench"], capture_output=True, text=True, check=False)
        self.assertEqual(done.returncode, 0, done.stderr)
        self.assertIn("pin_hw_cycles_per_block", done.stdout)


class Registered(unittest.TestCase):
    def test_the_c_tests_are_in_both_runners_and_the_headers_have_floors(self):
        host = (ROOT / "tools/host_tests.py").read_text(encoding="utf-8")
        build = (ROOT / "tools/build_firmware.py").read_text(encoding="utf-8")
        floors = (ROOT / "tools/host_coverage_floor.json").read_text(encoding="utf-8")
        for test in ("test_pin_hash_cfg", "test_hash_hmac", "test_hash_cm7", "test_ui_pin_hw_hmac", "test_pin_bench_cm7"):
            self.assertIn(f"tests/{test}.c", host)
            self.assertIn(test, build)
        for module in ("Common/pin_hash_cfg.h", "Common/hash_hmac.h"):
            self.assertIn(module, floors)
        for token in ("HashCm7.c", "PinBenchCm7.c", "UI_PIN_HW_HMAC"):
            self.assertIn(token, host)
            self.assertIn(token, build)


if __name__ == "__main__":
    unittest.main()
