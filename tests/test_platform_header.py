# =============================================================================
# HYDRA-UMC - tests/test_platform_header.py
# Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
# GPL-3.0-or-later - see LICENSE
# =============================================================================
"""The platform header the firmware will read is what docs/platform_profiles.json says, for each platform. Evidence: simulator (the header is parsed by the test)."""
import re
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))

import gen_platform_header as gen  # noqa: E402
import platform_profile as pp  # noqa: E402


def block(text: str, macro: str) -> dict[str, str]:
    """The #define lines between `#if/#elif defined(macro)` and the next `#elif` or `#endif` at that level."""
    lines = text.splitlines()
    start = next(i for i, line in enumerate(lines) if re.match(rf"#(if|elif) defined\({macro}\)$", line))
    values: dict[str, str] = {}
    depth = 0
    for line in lines[start + 1 :]:
        if line.startswith("#ifndef"):
            depth += 1
        elif line.startswith("#endif") and depth:
            depth -= 1
        elif line.startswith(("#elif", "#endif")):
            break
        match = re.match(r"#define (\w+) ([^ /]+)", line)
        if match:
            values[match.group(1)] = match.group(2)
    return values


def number(token: str) -> int:
    return int(re.sub(r"[UL]+$", "", token), 0)


class PlatformHeaderTests(unittest.TestCase):
    def setUp(self):
        self.document = pp.load()
        self.text = gen.render(self.document)

    def test_the_header_in_the_repository_is_what_the_profiles_say(self):
        self.assertEqual(gen.HEADER_PATH.read_bytes().decode("utf-8").replace("\r\n", "\n"), self.text)
        self.assertEqual(gen.main(["--check"]), 0)

    def test_each_platform_block_carries_the_numbers_of_its_profile(self):
        for macro, name in (("HYDRA_PLATFORM_H745", "h745_current"), ("HYDRA_PLATFORM_H757", "h757_target")):
            profile = self.document["profiles"][name]
            values = block(self.text, macro)
            bus = profile["stack_bus"]
            self.assertEqual(number(values["HYDRA_STACK_BUS_PRESCALER"]), bus["prescaler"], name)
            self.assertEqual(number(values["HYDRA_STACK_BUS_TIME_SEG1"]), bus["time_segment_1"], name)
            self.assertEqual(number(values["HYDRA_STACK_BUS_TIME_SEG2"]), bus["time_segment_2"], name)
            self.assertEqual(number(values["HYDRA_STACK_BUS_SYNC_JUMP_WIDTH"]), bus["sync_jump_width"], name)
            self.assertEqual(number(values["HYDRA_STACK_BUS_KERNEL_CLOCK_HZ"]), bus["kernel_clock_hz"], name)
            self.assertEqual(number(values["HYDRA_STACK_BUS_BIT_RATE_BPS"]), 1_000_000, name)
            for peripheral, owner in profile["peripheral_owner"].items():
                self.assertEqual(values[f"HYDRA_OWNER_{peripheral}"], f"HYDRA_OWNER_{owner}", f"{name} {peripheral}")
            for region in profile["memory_map"]["regions"]:
                base = f"HYDRA_MEM_{region['name']}"
                self.assertEqual(number(values[f"{base}_ORIGIN"]), region["origin"], f"{name} {region['name']}")
                self.assertEqual(number(values[f"{base}_LENGTH"]), region["length"], f"{name} {region['name']}")

    def test_the_production_board_is_the_default_and_the_earlier_board_is_an_explicit_profile(self):
        block = self.text.split("#if !defined(HYDRA_PLATFORM_H745) && !defined(HYDRA_PLATFORM_H757)", 1)[1].split("#endif", 3)
        self.assertIn("#ifndef HYDRA_DEFAULT_PLATFORM_H757", block[0])
        self.assertIn("#define HYDRA_DEFAULT_PLATFORM_H757 1", block[0])
        self.assertLess(block[1].index("#define HYDRA_PLATFORM_H757 1"), block[1].index("#define HYDRA_PLATFORM_H745 1"))
        # the only workflow that builds the earlier board names it, with the switch at 0 (the comparison of the images of that profile)
        for path in sorted((ROOT / ".github" / "workflows").glob("*.yml")):
            for line in path.read_text(encoding="utf-8").splitlines():
                if "HYDRA_DEFAULT_PLATFORM_H757" in line and not line.lstrip().startswith("#"):
                    self.assertEqual(path.name, "h745-invariance.yml", line.strip())
                    self.assertIn("HYDRA_DEFAULT_PLATFORM_H757=0", line)

    def test_the_explicit_h745_profile_keeps_the_role_of_the_cm5_path(self):
        self.assertIn("#define HYDRA_PLATFORM_H745 1", self.text)
        self.assertEqual(block(self.text, "HYDRA_PLATFORM_H745")["HYDRA_SPI_ROLE"], "HYDRA_SPI_ROLE_SLAVE")

    def test_the_production_board_is_the_spi_master_by_default_and_the_role_can_be_set(self):
        self.assertEqual(block(self.text, "HYDRA_PLATFORM_H757")["HYDRA_SPI_ROLE"], "HYDRA_SPI_ROLE_MASTER")
        self.assertEqual(self.text.count("#ifndef HYDRA_SPI_ROLE"), 2)  # a build may set the role on the command line

    def test_the_cm7_owns_the_host_peripherals_of_the_production_board_and_the_cm4_those_of_today(self):
        h757 = block(self.text, "HYDRA_PLATFORM_H757")
        h745 = block(self.text, "HYDRA_PLATFORM_H745")
        for peripheral in ("HOST_SPI", "FDCAN1", "I2C4"):
            self.assertEqual(h757[f"HYDRA_OWNER_{peripheral}"], "HYDRA_OWNER_CM7")
            self.assertEqual(h745[f"HYDRA_OWNER_{peripheral}"], "HYDRA_OWNER_CM4")

    def test_the_host_link_is_spi1_on_the_bench_board_and_spi3_on_the_production_board(self):
        h757 = block(self.text, "HYDRA_PLATFORM_H757")
        h745 = block(self.text, "HYDRA_PLATFORM_H745")
        self.assertEqual(h745["HYDRA_HOST_SPI_INSTANCE"], "1")
        self.assertEqual(h757["HYDRA_HOST_SPI_INSTANCE"], "3")
        self.assertIn("HYDRA_OWNER_SPI3", h757)
        self.assertNotIn("HYDRA_OWNER_SPI1", h757)
        self.assertNotIn("HYDRA_OWNER_SPI3", h745)
        self.assertEqual(h757["HYDRA_HOST_SPI_CLOCK_HZ"], "12500000UL")
        self.assertNotIn("HYDRA_HOST_SPI_CLOCK_HZ", h745)

    def test_a_second_platform_or_a_wrong_role_does_not_compile(self):
        self.assertIn("#error \"choose one platform", self.text)
        self.assertIn("#error \"HYDRA_SPI_ROLE must be", self.text)
        self.assertTrue(self.text.endswith("#endif /* HYDRA_PLATFORM_PROFILE_H */\n"))

    def test_only_the_sources_that_set_up_the_stack_bus_include_the_header(self):
        including = {
            path.relative_to(ROOT).as_posix()
            for path in (ROOT / "src").rglob("*.[ch]")
            if path.name != "platform_profile.h" and "platform_profile.h" in path.read_text(encoding="utf-8", errors="ignore")
        }
        self.assertEqual(including, {"src/mcu_stm32h757/CM4/KinematicBrainCan.c", "src/mcu_stm32h757/CM4/STM32H757XI_CM4_main.c", "src/mcu_stm32h757/CM4/boot/bootloader_main.c", "src/mcu_stm32h757/CM4/boot/bootloader_protocol.c", "src/mcu_stm32h757/CM4/boot/fdcan1_kernel_clock.h", "src/mcu_stm32h757/Common/clock_tree.h", "src/mcu_stm32h757/Common/sdram_banks.h", "src/mcu_stm32h757/Common/sdram_init.h", "src/mcu_stm32h757/Common/nor_flash.h", "src/mcu_stm32h757/Common/boot_roles.h", "src/mcu_stm32h757/Common/ipc_link.h", "src/mcu_stm32h757/Common/spi_boot_master_fsm.h", "src/mcu_stm32h757/CM7/Cm7Bringup.c", "src/mcu_stm32h757/CM7/HostLinkSpi3.c","src/mcu_stm32h757/CM7/TmcCardSpi6.c", "src/mcu_stm32h757/CM7/NorSpi5.c"})


if __name__ == "__main__":
    unittest.main()
