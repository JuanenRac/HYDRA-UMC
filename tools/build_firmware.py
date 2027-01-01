#!/usr/bin/env python3
# =============================================================================
# HYDRA-UMC - tools/build_firmware.py
# Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
# GPL-3.0-or-later - see LICENSE
#
# The firmware build as one script that runs the same everywhere. It replaced build_firmware.sh and build_firmware.bat; before they were removed it was
# built to leave the same files in firmware/ byte for byte (checked with the real arm-none-eabi-gcc), print the same lines and run the same commands.
# tests/test_build_firmware_port.py runs it with stand-in tools.
#
#   the toolchain check and the logic tests of the host (plain gcc)
#   the compilation and the linking of the three boards (steps 2 to 10b)
#   the move into firmware/, the manifest and the summary (step 11)
#
# Building does not change any version. Raise one explicitly with: python3 bump_firmware_versions.py
#
#   python3 tools/build_firmware.py --host-tests-only        runs stage 1 and stops
#   python3 tools/build_firmware.py --compile-only [TARGET]  runs stage 2 and stops (TARGET: all, g474 or h745)
#   python3 tools/build_firmware.py [--clean] [TARGET]       runs the whole build
#
# Environment: HYDRA_UMC_SKIP_HOST_TESTS=1 skips the logic tests of the host; HOST_CC names the host compiler (else cc, else gcc).
# =============================================================================
from __future__ import annotations

import argparse
import os
import shutil
import subprocess
import sys
from dataclasses import dataclass
from pathlib import Path
from typing import Callable, Sequence

sys.path.insert(0, str(Path(__file__).resolve().parent))
import long_slot_plan  # noqa: E402

#: How a command is run: the arguments, whether its standard output is thrown away. Returns the exit status.
Runner = Callable[[Sequence[str], bool], int]

TWEETNACL = "@tweetnacl"


def default_runner(command: Sequence[str], quiet: bool) -> int:
    try:
        return subprocess.run(list(command), stdout=subprocess.DEVNULL if quiet else None, check=False).returncode
    except OSError:
        return 127


class Report:
    """The counters and the printed lines of the build (the same words as the shell script)."""

    def __init__(self, out: Callable[[str], None] = print) -> None:
        self.passed = 0
        self.warned = 0
        self.failed = 0
        self.out = out

    def ok(self, text: str) -> None:
        self.out(f"  OK   {text}")
        self.passed += 1

    def warn(self, text: str) -> None:
        self.out(f"  WARN {text}")
        self.warned += 1

    def fail(self, text: str) -> None:
        self.out(f"  FAIL {text}")
        self.failed += 1

    def step(self, title: str) -> None:
        self.out("")
        self.out(f"=== {title} ===")

    def summary(self) -> None:
        self.out("")
        self.out(f"{self.passed} passed, {self.warned} warnings, {self.failed} failed")


class BuildStopped(Exception):
    """A step failed: the summary is printed and the build ends with status 1, as the shell script does."""


@dataclass(frozen=True)
class Compile:
    """One compilation of a test of the host: `tests/<test>.c` plus `sources`, into `build/<binary>`."""

    binary: str
    test: str
    includes: tuple[str, ...] = ()
    defines: tuple[str, ...] = ()
    std: str = "c11"
    extra: tuple[str, ...] = ()
    sources: tuple[str, ...] = ()
    quiet: bool = True

    def __post_init__(self) -> None:
        # the sources default to the H757; a test that names no platform keeps the meaning it was written with (the explicit H745 profile)
        if any("mcu_stm32h757" in i for i in self.includes) and not any("PLATFORM" in d for d in self.defines):
            object.__setattr__(self, "defines", (*self.defines, "-DHYDRA_DEFAULT_PLATFORM_H757=0"))

    def command(self, root: str, cc: str, tweetnacl_object: str) -> list[str]:
        sources = [tweetnacl_object if s == TWEETNACL else f"{root}/{s}" for s in self.sources]
        return [
            cc,
            f"-std={self.std}",
            "-Wall",
            "-Wextra",
            *self.extra,
            *self.defines,
            *[f"-I{root}/{i}" for i in self.includes],
            "-o",
            f"{root}/build/{self.binary}",
            f"{root}/tests/{self.test}.c",
            *sources,
        ]


@dataclass(frozen=True)
class Case:
    """Compile one or more programs and run each; `ok` is printed when all of them passed.

    `compiled` is printed after the compilation when the shell script reports the compilation on its own line. `rerun_on_failure` runs a program
    again with its output shown when it failed. `syntax_only` is a command that is only compiled for its syntax (nothing is run).
    """

    ok: str
    compiles: tuple[Compile, ...] = ()
    compiled: str = ""
    rerun_on_failure: bool = False
    fail: str = ""
    fail_compile: str = ""
    syntax_only: tuple[str, ...] = ()


def _t(ok: str, binary: str, test: str, includes: Sequence[str] = (), defines: Sequence[str] = (), **kw) -> Case:
    quiet = kw.pop("quiet", True)
    case_kw = {k: kw.pop(k) for k in ("compiled", "rerun_on_failure", "fail", "fail_compile") if k in kw}
    return Case(ok=ok, compiles=(Compile(binary, test, tuple(includes), tuple(defines), quiet=quiet, **kw),), **case_kw)


H757_COMMON = "src/mcu_stm32h757/Common"
CM4 = "src/mcu_stm32h757/CM4"
CM4_BOOT = "src/mcu_stm32h757/CM4/boot"
G474 = "src/mcu_stm32g474"
G474_BOOT = "src/mcu_stm32g474/boot"
BOOT_DIRS = (G474_BOOT, CM4_BOOT, "src/mcu_stm32h757/CM7/boot")
GNU = {"std": "gnu11", "extra": ("-Wno-int-to-pointer-cast",)}


def host_cases(root: str) -> list[Case]:
    """The logic tests of the host, in the order of the shell script, with the words it prints."""
    cases: list[Case] = []
    cases.append(_t("relay_rx_queue host logic tests passed", "host_tests", "test_relay_rx_queue", ["tests", "src"], quiet=False))
    for d in (G474, CM4):
        cases.append(
            _t(
                f"dlc_to_fdcan_data_length host logic tests passed for {root}/{d}",
                "host_tests_dlc",
                "test_dlc_to_fdcan_data_length",
                [d],
                quiet=False,
                compiled=f"dlc_to_fdcan_data_length host test suite compiled for {root}/{d}",
            )
        )
    for d in BOOT_DIRS:
        cases.append(
            _t(
                f"boot_decision host logic tests passed for {root}/{d}",
                "host_tests_boot_decision",
                "test_boot_decision",
                [d],
                quiet=False,
                compiled=f"boot_decision host test suite compiled for {root}/{d}",
            )
        )
    cases.append(_t("flash_geometry host logic tests passed", "host_tests_flash_geometry", "test_flash_geometry", [G474_BOOT], quiet=False))
    cases.append(_t("relay_send_reassembly host logic tests passed", "host_tests_relay_send_reassembly", "test_relay_send_reassembly", [G474], quiet=False))
    cases.append(_t("relay_ids host logic tests passed", "host_tests_relay_ids", "test_relay_ids", [G474], quiet=False))
    cases.append(_t("spi_frame_crc host logic tests passed", "host_tests_spi_frame_crc", "test_spi_frame_crc", [CM4_BOOT], quiet=False))
    cases.append(_t("spi_boot_master host logic tests passed", "host_tests_spi_boot_master", "test_spi_boot_master", [H757_COMMON, "tests"], quiet=False))
    cases.append(_t("spi_boot_master_fsm host logic tests passed", "host_tests_spi_boot_master_fsm", "test_spi_boot_master_fsm", [H757_COMMON, "tests"], quiet=False))
    cases.append(_t("spi_boot_master_fsm host logic tests passed with the H745 profile", "host_tests_spi_boot_master_fsm_h745", "test_spi_boot_master_fsm", [H757_COMMON, "tests"], ["-DHYDRA_DEFAULT_PLATFORM_H757=0"], quiet=False))
    cases.append(_t("clock_tree host logic tests passed", "host_tests_clock_tree", "test_clock_tree", [H757_COMMON], ["-DHYDRA_PLATFORM_H757"], quiet=False))
    for variant, label in (
        (("-DEXPECT_PLATFORM=757",), "default"),
        (("-DEXPECT_PLATFORM=745", "-DHYDRA_DEFAULT_PLATFORM_H757=0"), "-DHYDRA_DEFAULT_PLATFORM_H757=0"),
        (("-DEXPECT_PLATFORM=757", "-DHYDRA_DEFAULT_PLATFORM_H757=1"), "-DHYDRA_DEFAULT_PLATFORM_H757=1"),
        (("-DEXPECT_PLATFORM=757", "-DHYDRA_PLATFORM_H757"), "-DHYDRA_PLATFORM_H757"),
        (("-DEXPECT_PLATFORM=745", "-DHYDRA_DEFAULT_PLATFORM_H757=1", "-DHYDRA_PLATFORM_H745"), "-DHYDRA_PLATFORM_H745 beats the switch"),
    ):
        cases.append(_t(f"platform_default host logic tests passed [{label}]", "host_tests_platform_default", "test_platform_default", [H757_COMMON], list(variant), quiet=False))
    for variant, label in (
        ((), "(bank 1 only, the default)"),
        (("-DHYDRA_SDRAM_BANK2_ENABLED=1",), "-DHYDRA_SDRAM_BANK2_ENABLED=1"),
        (("-DHYDRA_SDRAM_BANK1_ENABLED=0", "-DHYDRA_SDRAM_BANK2_ENABLED=1"), "-DHYDRA_SDRAM_BANK1_ENABLED=0 -DHYDRA_SDRAM_BANK2_ENABLED=1"),
    ):
        cases.append(
            _t(
                f"sdram_init host logic tests passed {label}",
                "host_tests_sdram_init",
                "test_sdram_init",
                [H757_COMMON, "tests"],
                ["-DHYDRA_PLATFORM_H757", *variant],
                quiet=False,
            )
        )
    for variant, label in (
        ((), "(bank 1 only, the default)"),
        (("-DHYDRA_SDRAM_BANK2_ENABLED=1",), "-DHYDRA_SDRAM_BANK2_ENABLED=1"),
        (("-DHYDRA_SDRAM_BANK2_ENABLED=1", "-DHYDRA_SDRAM_BANK2_PROBE=1"), "-DHYDRA_SDRAM_BANK2_ENABLED=1 -DHYDRA_SDRAM_BANK2_PROBE=1"),
    ):
        cases.append(
            _t(
                f"sdram_banks host logic tests passed {label}",
                "host_tests_sdram_banks",
                "test_sdram_banks",
                [H757_COMMON],
                ["-DHYDRA_PLATFORM_H757", *variant],
                quiet=False,
            )
        )
    cases.append(_t("tmc_card host logic tests passed", "host_tests_tmc_card", "test_tmc_card", [H757_COMMON]))
    cases.append(
        _t(
            "tmc_card_spi6 host logic tests passed",
            "host_tests_tmc_card_spi6",
            "test_tmc_card_spi6",
            ["tests/stubs/h7spi6", "src/mcu_stm32h757/CM7", H757_COMMON],
            ["-DHYDRA_PLATFORM_H757", "-DHYDRA_TMC_CARD_SPI6=1"],
            sources=("src/mcu_stm32h757/CM7/TmcCardSpi6.c",),
        )
    )
    cases.append(
        _t(
            "display_ltdc host logic tests passed",
            "host_tests_display_ltdc",
            "test_display_ltdc",
            ["tests/stubs/h7ltdc", "src/mcu_stm32h757/CM7", H757_COMMON],
            ["-DHYDRA_PLATFORM_H757", "-DHYDRA_DISPLAY_LTDC=1"],
            sources=("src/mcu_stm32h757/CM7/DisplayLtdc.c",),
        )
    )
    cases.append(_t("nor_flash host logic tests passed", "host_tests_nor_flash", "test_nor_flash", [H757_COMMON], ["-DHYDRA_PLATFORM_H757"], quiet=False))
    cases.append(_t("nor_backup_glue host logic tests passed", "host_tests_nor_backup_glue", "test_nor_backup_glue", [H757_COMMON], ["-DHYDRA_PLATFORM_H757"]))
    cases.append(
        _t(
            "nor_spi5 host logic tests passed",
            "host_tests_nor_spi5",
            "test_nor_spi5",
            ["tests/stubs/h7spi5", "src/mcu_stm32h757/CM7", H757_COMMON],
            ["-DHYDRA_PLATFORM_H757", "-DHYDRA_NOR_SPI5=1"],
            sources=("src/mcu_stm32h757/CM7/NorSpi5.c",),
        )
    )
    cases.append(_t("memtest host logic tests passed", "host_tests_memtest", "test_memtest", [H757_COMMON], quiet=False))
    cases.append(_t("clock_config host logic tests passed", "host_tests_clock_config", "test_clock_config", [H757_COMMON, "tests"], ["-DHYDRA_PLATFORM_H757"], quiet=False))
    cases.append(_t("clock_config host logic tests passed with the H757 as the default platform", "host_tests_clock_config_default", "test_clock_config", [H757_COMMON, "tests"], ["-DHYDRA_DEFAULT_PLATFORM_H757=1"], quiet=False))
    for variant, label in (
        ((), "default"),
        (("-DHYDRA_PLATFORM_H757",), "-DHYDRA_PLATFORM_H757"),
        (("-DHYDRA_IPC_REQUIRE_CRC=1",), "-DHYDRA_IPC_REQUIRE_CRC=1"),
        (("-DHYDRA_PLATFORM_H757", "-DHYDRA_IPC_REQUIRE_CRC=1"), "-DHYDRA_PLATFORM_H757 -DHYDRA_IPC_REQUIRE_CRC=1"),
    ):
        cases.append(_t(f"ipc_link host logic tests passed [{label}]", "host_tests_ipc_link", "test_ipc_link", [H757_COMMON], list(variant), quiet=False))
    for variant in (("-DCORE_CM4",), ("-DCORE_CM7",), ("-DCORE_CM4", "-DHYDRA_PLATFORM_H757"), ("-DCORE_CM7", "-DHYDRA_PLATFORM_H757")):
        cases.append(
            _t(
                f"boot_roles host logic tests passed [{' '.join(variant)}]",
                "host_tests_boot_roles",
                "test_boot_roles",
                [H757_COMMON],
                list(variant),
                quiet=False,
            )
        )
    for n in (0, 1):
        cases.append(
            _t(
                f"test_ipc_mailbox host logic tests passed (HYDRA_IPC_REQUIRE_CRC={n})",
                f"host_tests_ipc_mailbox_{n}",
                "test_ipc_mailbox",
                [H757_COMMON, CM4_BOOT],
                [f"-DHYDRA_IPC_REQUIRE_CRC={n}"],
            )
        )
    cases.append(_t("ipc_server host logic tests passed", "host_tests_ipc_server", "test_ipc_server", [H757_COMMON, CM4], ["-DHYDRA_PLATFORM_H757"]))
    cases.append(_t("estop_link host logic tests passed", "host_tests_estop_link", "test_estop_link", [H757_COMMON, CM4], ["-DHYDRA_PLATFORM_H757"]))
    app_flags = {
        0: ["-DHYDRA_FDCAN_KERNEL_CLOCK_EXPLICIT=0"],
        1: [
            "-DHYDRA_FDCAN_KERNEL_CLOCK_EXPLICIT=1",
            "-DHYDRA_APP_ENTER_BOOTLOADER=1",
            "-DHYDRA_HEALTH_FRAME=1",
            "-DHYDRA_BOOT_REPORT=1",
            "-DHYDRA_INIT_FAULT_LATCH=1",
        ],
    }
    for n in (0, 1):
        cases.append(_t(f"test_app_support host logic tests passed (switches on: {n})", f"host_tests_app_support_{n}", "test_app_support", [G474], app_flags[n]))
    cases.append(_t("spi_system host logic tests passed", "host_tests_spi_system", "test_spi_system", [CM4]))
    for n in (0, 1):
        cases.append(_t(f"spi_app host logic tests passed (switches on: {n})", f"host_tests_spi_app_{n}", "test_spi_app", [CM4, CM4_BOOT], [f"-DSPI_APP_TEST_SWITCHES={n}"]))
    cases.append(_t("rcc_owner host logic tests passed", "host_tests_rcc_owner", "test_rcc_owner", [CM4]))
    for d in BOOT_DIRS:
        cases.append(
            _t(
                f"flash_layer host logic tests passed ({d})",
                "host_tests_flash_layer_" + d.replace("/", "_"),
                "test_flash_layer",
                [d],
                ["-DHYDRA_TEST_ADOPTION"] if d == G474_BOOT else [],
            )
        )
    for d in (CM4_BOOT, "src/mcu_stm32h757/CM7/boot"):
        for gate in (0, 1):
            cases.append(
                _t(
                    f"readout_gate host logic tests passed ({d}, read-out gate {gate})",
                    "host_tests_readout_gate_" + d.replace("/", "_") + f"_gate{gate}",
                    "test_readout_gate_h7",
                    [d],
                    [f"-DHYDRA_READBACK_GATE={gate}"],
                )
            )
    cases.append(
        Case(
            ok="estop_can host logic tests passed (controller board node, kinematic brain)",
            compiles=(
                Compile("host_tests_estop_can", "test_estop_can", ("tests", G474)),
                Compile("host_tests_estop_can", "test_estop_can", ("tests", CM4), ("-DESTOP_TEST_BRAIN",)),
            ),
        )
    )
    cases.append(_t("enabling_device host logic tests passed", "host_tests_enabling_device", "test_enabling_device", ["tests", CM4]))
    cases.append(
        Case(
            ok="zones_frame host logic tests passed (switch on and off)",
            compiles=(
                Compile("host_tests_zones_frame", "test_zones_frame", ("tests", CM4), ("-DHYDRA_ZONES_CAN_FILTER=1",)),
                Compile("host_tests_zones_frame", "test_zones_frame", ("tests", CM4), ("-DHYDRA_ZONES_CAN_FILTER=0",)),
            ),
        )
    )
    cases.append(_t("expansion_slots host logic tests passed", "host_tests_expansion_slots", "test_expansion_slots", [H757_COMMON, "tests"]))
    cases.append(_t("host_link_master host logic tests passed", "host_tests_host_link_master", "test_host_link_master", [H757_COMMON, CM4_BOOT, "tests"]))
    for variant, label in (((), "default"), (("-DHYDRA_PLATFORM_H757",), "-DHYDRA_PLATFORM_H757")):
        cases.append(_t(f"gateway_dispatch host logic tests passed [{label}]", "host_tests_gateway_dispatch", "test_gateway_dispatch", [H757_COMMON, CM4_BOOT, "tests"], list(variant), quiet=False))
    cases.append(_t("gateway_stack_a host logic tests passed", "host_tests_gateway_stack_a", "test_gateway_stack_a", [H757_COMMON, CM4_BOOT, "tests"]))
    cases.append(
        _t(
            "gateway_fdcan1 host logic tests passed",
            "host_tests_gateway_fdcan1",
            "test_gateway_fdcan1",
            ["tests/stubs/h7fdcan", "src/mcu_stm32h757/CM7", H757_COMMON],
            ["-DHYDRA_GATEWAY_FDCAN1=1"],
            sources=("src/mcu_stm32h757/CM7/GatewayFdcan1.c",),
        )
    )
    cases.append(_t("gateway_field host logic tests passed", "host_tests_gateway_field", "test_gateway_field", [H757_COMMON, CM4_BOOT, "tests"]))
    cases.append(
        _t(
            "gateway_fdcan2 host logic tests passed",
            "host_tests_gateway_fdcan2",
            "test_gateway_fdcan2",
            ["tests/stubs/h7fdcan", "src/mcu_stm32h757/CM7", H757_COMMON],
            ["-DHYDRA_GATEWAY_FDCAN2=1"],
            sources=("src/mcu_stm32h757/CM7/GatewayFdcan2.c",),
        )
    )
    cases.append(_t("fdcan_plan host logic tests passed", "host_tests_fdcan_plan", "test_fdcan_plan", [H757_COMMON], ["-DHYDRA_PLATFORM_H757"]))
    cases.append(_t("gateway_self host logic tests passed", "host_tests_gateway_self", "test_gateway_self", [H757_COMMON]))
    cases.append(
        _t(
            "fdcan1_start host logic tests passed",
            "host_tests_fdcan1_start",
            "test_fdcan1_start",
            ["tests/stubs/h7fdcanstart", "src/mcu_stm32h757/CM7", H757_COMMON],
            ["-DHYDRA_FDCAN1_START=1"],
            sources=("src/mcu_stm32h757/CM7/Fdcan1Start.c",),
        )
    )
    cases.append(_t("boot_link host logic tests passed", "host_tests_boot_link", "test_boot_link", [CM4_BOOT]))
    cases.append(_t("boot_relay_wait host logic tests passed", "host_tests_boot_relay_wait", "test_boot_relay_wait", ["tests/stubs/h7protocol", CM4_BOOT, CM4, H757_COMMON], **GNU))
    for name, defines in (("zones_on", ["-DHYDRA_ZONES_CAN_FILTER=1"]), ("zones_off", ["-DHYDRA_ZONES_CAN_FILTER=0"]), ("clock_as_reset", ["-DHYDRA_FDCAN1_KERNEL_CLOCK_EXPLICIT=0"])):
        cases.append(
            _t(
                f"kinematic_brain_can host logic tests passed ({name})",
                f"host_tests_kinematic_brain_can_{name}",
                "test_kinematic_brain_can",
                ["tests/stubs/h7braincan", CM4, CM4_BOOT, H757_COMMON],
                defines,
                sources=(f"{CM4}/KinematicBrainCan.c",),
                **GNU,
            )
        )
    cases.append(_t("task_watchdog host logic tests passed", "host_tests_task_watchdog", "test_task_watchdog", ["tests", CM4]))
    cases.append(_t("slot_scan_node host logic tests passed", "host_tests_slot_scan_node", "test_slot_scan_node", ["tests", G474_BOOT]))
    cases.append(
        _t(
            "ui_flush_plan host logic tests passed",
            "host_tests_ui_flush_plan",
            "test_ui_flush_plan",
            [H757_COMMON],
        )
    )
    cases.append(_t("ui_tick_plan host logic tests passed", "host_tests_ui_tick_plan", "test_ui_tick_plan", [H757_COMMON]))
    cases.append(_t("touch_gt911 host logic tests passed", "host_tests_touch_gt911", "test_touch_gt911", [H757_COMMON]))
    cases.append(_t("ui_glue host logic tests passed", "host_tests_ui_glue", "test_ui_glue", [H757_COMMON]))
    cases.append(
        _t(
            "ui_task host logic tests passed",
            "host_tests_ui_task",
            "test_ui_task",
            ["tests/stubs/ui_library", "src/mcu_stm32h757/CM7", H757_COMMON],
            ["-DHYDRA_UI_TASK=1", "-DHYDRA_UI_LIBRARY_DOUBLE=1"],
            sources=("src/mcu_stm32h757/CM7/UiTask.c",),
        )
    )
    cases.append(
        _t(
            "head_link host logic tests passed",
            "host_tests_head_link",
            "test_head_link",
            [G474],
            [],
        )
    )
    cases.append(
        _t(
            "flash_wait host logic tests passed",
            "host_tests_flash_wait",
            "test_flash_wait",
            ["src/mcu_stm32h757/Common"],
            [],
        )
    )
    cases.append(
        _t(
            "boot_tick host logic tests passed",
            "host_tests_boot_tick",
            "test_boot_tick",
            ["src/mcu_stm32h757/Common"],
            [],
        )
    )
    cases.append(
        _t(
            "ui_runtime_task host logic tests passed",
            "host_tests_ui_runtime_task",
            "test_ui_runtime_task",
            ["src/mcu_stm32h757/CM7", "src/mcu_stm32h757/CM4", "src/ui_h757/core"],
            ["-DHYDRA_UI_RUNTIME_CM7=1"],
            sources=(
                "src/mcu_stm32h757/CM7/UiRuntimeTask.c",
                "src/ui_h757/core/ui_runtime.c",
                "src/ui_h757/core/ui_core.c",
                "src/ui_h757/core/ui_link.c",
                "src/ui_h757/core/ui_pin.c",
                "src/ui_h757/core/ui_pin_order.c",
            ),
        )
    )
    cases.append(
        _t(
            "ui_link_spi host logic tests passed",
            "host_tests_ui_link_spi",
            "test_ui_link_spi",
            ["src/ui_h757/core"],
            ["-DHYDRA_UI_LINK_SPI=1"],
            sources=("src/ui_h757/core/ui_link_spi.c", "src/ui_h757/core/ui_link.c", "src/ui_h757/core/ui_pin.c"),
        )
    )
    cases.append(
        _t(
            "ui_lvgl host logic tests passed",
            "host_tests_ui_lvgl",
            "test_ui_lvgl",
            ["tests/stubs/ui_screens_library", "src/ui_h757/core", "src/ui_h757/test"],
            ["-DHYDRA_UI_LVGL_SCREENS=1", "-DHYDRA_UI_LIBRARY_DOUBLE=1"],
            sources=("src/ui_h757/core/ui_lvgl.c", "src/ui_h757/core/ui_lvgl_screens.c", "src/ui_h757/core/ui_core.c"),
        )
    )
    cases.append(
        _t(
            "dsi_host host logic tests passed",
            "host_tests_dsi_host",
            "test_dsi_host",
            ["tests/stubs/h7dsi", "src/mcu_stm32h757/CM7", H757_COMMON],
            ["-DHYDRA_DSI_HOST=1"],
            sources=("src/mcu_stm32h757/CM7/DsiHost.c",),
        )
    )
    cases.append(
        _t(
            "adc_plan host logic tests passed",
            "host_tests_adc_plan",
            "test_adc_plan",
            [H757_COMMON],
        )
    )
    cases.append(
        _t(
            "adc_reader host logic tests passed",
            "host_tests_adc_reader",
            "test_adc_reader",
            ["tests/stubs/h7adc", "src/mcu_stm32h757/CM7", H757_COMMON],
            ["-DHYDRA_ADC_CM7=1"],
            sources=("src/mcu_stm32h757/CM7/AdcReader.c",),
        )
    )
    cases.append(
        _t(
            "dsi_plan host logic tests passed",
            "host_tests_dsi_plan",
            "test_dsi_plan",
            [H757_COMMON],
        )
    )
    cases.append(
        _t(
            "panel_start host logic tests passed",
            "host_tests_panel_start",
            "test_panel_start",
            [H757_COMMON],
        )
    )
    cases.append(
        _t(
            "rcc_cm7 host logic tests passed",
            "host_tests_rcc_cm7",
            "test_rcc_cm7",
            ["tests/stubs/h7rcc", "src/mcu_stm32h757/CM7", H757_COMMON],
            ["-DHYDRA_PLATFORM_H757", "-DHYDRA_RCC_CM7=1"],
            sources=("src/mcu_stm32h757/CM7/RccCm7.c",),
        )
    )
    cases.append(
        _t(
            "sdram_fmc host logic tests passed",
            "host_tests_sdram_fmc",
            "test_sdram_fmc",
            ["tests/stubs/h7fmc", "src/mcu_stm32h757/CM7", H757_COMMON],
            ["-DHYDRA_PLATFORM_H757", "-DHYDRA_SDRAM_FMC=1"],
            sources=("src/mcu_stm32h757/CM7/SdramFmc.c",),
        )
    )
    cases.append(
        _t(
            "cm7_bringup host logic tests passed",
            "host_tests_cm7_bringup",
            "test_cm7_bringup",
            [H757_COMMON],
        )
    )
    cases.append(
        _t(
            "cm7_bringup_start host logic tests passed",
            "host_tests_cm7_bringup_start",
            "test_cm7_bringup_start",
            ["tests/stubs/h7bringup", "src/mcu_stm32h757/CM7", H757_COMMON],
            ["-DHYDRA_PLATFORM_H757", "-DHYDRA_CM7_BRINGUP=1", "-DHYDRA_RCC_CM7=1", "-DHYDRA_SDRAM_FMC=1"],
            sources=("src/mcu_stm32h757/CM7/Cm7Bringup.c", "src/mcu_stm32h757/CM7/RccCm7.c", "src/mcu_stm32h757/CM7/SdramFmc.c"),
        )
    )
    cases.append(
        _t(
            "cm7_bringup_buses host logic tests passed",
            "host_tests_cm7_bringup_buses",
            "test_cm7_bringup_buses",
            ["tests/stubs/h7bringupbus", "src/mcu_stm32h757/CM7", "src/mcu_stm32h757/CM4", H757_COMMON],
            ["-DHYDRA_PLATFORM_H757", "-DHYDRA_CM7_BRINGUP=1", "-DHYDRA_RCC_CM7=1", "-DHYDRA_SDRAM_FMC=1", "-DHYDRA_FDCAN1_START=1", "-DHYDRA_FRAM_I2C4_CM7=1"],
            sources=(
                "src/mcu_stm32h757/CM7/Cm7Bringup.c",
                "src/mcu_stm32h757/CM7/RccCm7.c",
                "src/mcu_stm32h757/CM7/SdramFmc.c",
                "src/mcu_stm32h757/CM7/Fdcan1Start.c",
                "src/mcu_stm32h757/CM7/FramI2c4.c",
            ),
        )
    )
    cases.append(
        _t(
            "cm7_bringup_field host logic tests passed",
            "host_tests_cm7_bringup_field",
            "test_cm7_bringup_field",
            ["tests/stubs/h7bringupbus", "src/mcu_stm32h757/CM7", "src/mcu_stm32h757/CM4", H757_COMMON],
            ["-DHYDRA_PLATFORM_H757", "-DHYDRA_CM7_BRINGUP=1", "-DHYDRA_RCC_CM7=1", "-DHYDRA_FDCAN1_START=1", "-DHYDRA_FDCAN2_START=1"],
            sources=(
                "src/mcu_stm32h757/CM7/Cm7Bringup.c",
                "src/mcu_stm32h757/CM7/RccCm7.c",
                "src/mcu_stm32h757/CM7/Fdcan1Start.c",
            ),
        )
    )
    cases.append(
        _t(
            "cm7_bringup_stages host logic tests passed",
            "host_tests_cm7_bringup_stages",
            "test_cm7_bringup_stages",
            ["tests/stubs/h7bringupall", "src/mcu_stm32h757/CM7", H757_COMMON],
            [
                "-DHYDRA_PLATFORM_H757",
                "-DHYDRA_CM7_BRINGUP=1",
                "-DHYDRA_RCC_CM7=1",
                "-DHYDRA_SDRAM_FMC=1",
                "-DHYDRA_ADC_CM7=1",
                "-DHYDRA_DAC_CM7=1",
                "-DHYDRA_I2C_BUSES_CM7=1",
                "-DHYDRA_TMC_CARD_SPI6=1",
                "-DHYDRA_USB_HOST_CM7=1",
                "-DHYDRA_DSI_HOST=1",
                "-DHYDRA_PIN_HASH_CM7=1",
                "-DHYDRA_PIN_BENCH_CM7=1",
            ],
            sources=("src/mcu_stm32h757/CM7/Cm7Bringup.c",),
        )
    )
    cases.append(
        _t(
            "gateway_cm7 host logic tests passed",
            "host_tests_gateway_cm7",
            "test_gateway_cm7",
            ["tests/stubs/h7gateway", "src/mcu_stm32h757/CM7", CM4_BOOT, H757_COMMON],
            ["-DHYDRA_PLATFORM_H757", "-DHYDRA_GATEWAY_CM7=1", "-DHYDRA_HOST_LINK_MASTER=1", "-DHYDRA_GATEWAY_FDCAN1=1", "-DHYDRA_GATEWAY_FDCAN2=1"],
            sources=(
                "src/mcu_stm32h757/CM7/GatewayCm7.c",
                "src/mcu_stm32h757/CM7/HostLinkSpi3.c",
                "src/mcu_stm32h757/CM7/GatewayFdcan1.c",
                "src/mcu_stm32h757/CM7/GatewayFdcan2.c",
            ),
        )
    )
    cases.append(
        _t(
            "estop_cm7 host logic tests passed",
            "host_tests_estop_cm7",
            "test_estop_cm7",
            ["tests/stubs/h7estop", "src/mcu_stm32h757/CM7", H757_COMMON, CM4],
            ["-DHYDRA_PLATFORM_H757", "-DHYDRA_ESTOP_CM7=1", "-DHYDRA_ESTOP_LINE_CM7_PORT=GPIOK", "-DHYDRA_ESTOP_LINE_CM7_PIN=GPIO_PIN_0",
             "-DHYDRA_ESTOP_LINE_CM7_CLOCK_ENABLE=stub_line_clock_enable()"],
            sources=("src/mcu_stm32h757/CM7/EstopCm7.c",),
        )
    )
    cases.append(
        _t(
            "usb_host_plan host logic tests passed",
            "host_tests_usb_host_plan",
            "test_usb_host_plan",
            [H757_COMMON],
        )
    )
    cases.append(
        _t(
            "usb_host_fs host logic tests passed",
            "host_tests_usb_host_fs",
            "test_usb_host_fs",
            ["tests/stubs/h7usb", "src/mcu_stm32h757/CM7", H757_COMMON],
            ["-DHYDRA_USB_HOST_CM7=1"],
            sources=("src/mcu_stm32h757/CM7/UsbHostFs.c",),
        )
    )
    cases.append(
        _t(
            "dac_plan host logic tests passed",
            "host_tests_dac_plan",
            "test_dac_plan",
            [H757_COMMON],
        )
    )
    cases.append(
        _t(
            "dac_out host logic tests passed",
            "host_tests_dac_out",
            "test_dac_out",
            ["tests/stubs/h7dac", "src/mcu_stm32h757/CM7", H757_COMMON],
            ["-DHYDRA_DAC_CM7=1"],
            sources=("src/mcu_stm32h757/CM7/DacOut.c",),
        )
    )
    cases.append(
        _t(
            "i2c_buses host logic tests passed",
            "host_tests_i2c_buses",
            "test_i2c_buses",
            ["tests/stubs/h7i2cbuses", "src/mcu_stm32h757/CM7", H757_COMMON],
            ["-DHYDRA_I2C_BUSES_CM7=1"],
            sources=("src/mcu_stm32h757/CM7/I2cBuses.c",),
        )
    )
    cases.append(_t("i2c_plan host logic tests passed", "host_tests_i2c_plan", "test_i2c_plan", [H757_COMMON]))
    cases.append(_t("nor_backup_plan host logic tests passed", "host_tests_nor_backup_plan", "test_nor_backup_plan", [H757_COMMON]))
    cases.append(_t("boot_nor_stage host logic tests passed", "host_tests_boot_nor_stage", "test_boot_nor_stage", [H757_COMMON]))
    cases.append(_t("nor_spi5_pins host logic tests passed", "host_tests_nor_spi5_pins", "test_nor_spi5_pins", [H757_COMMON]))
    cases.append(_t("boot_spi_master_cfg host logic tests passed", "host_tests_boot_spi_master_cfg", "test_boot_spi_master_cfg", [H757_COMMON]))
    cases.append(_t("fmc_pins host logic tests passed", "host_tests_fmc_pins", "test_fmc_pins", [H757_COMMON]))
    cases.append(
        _t(
            "sdram_fmc_pins host logic tests passed (bank1)",
            "host_tests_sdram_fmc_pins_bank1",
            "test_sdram_fmc_pins",
            ["tests/stubs/h7fmcpins", "src/mcu_stm32h757/CM7", H757_COMMON],
            ["-DHYDRA_PLATFORM_H757", "-DHYDRA_SDRAM_FMC=1", "-DHYDRA_SDRAM_FMC_PINS=1", "-DTEST_CASE=1"],
            sources=("src/mcu_stm32h757/CM7/SdramFmc.c",),
            **GNU,
        )
    )
    cases.append(
        _t(
            "sdram_fmc_pins host logic tests passed (both_banks)",
            "host_tests_sdram_fmc_pins_both_banks",
            "test_sdram_fmc_pins",
            ["tests/stubs/h7fmcpins", "src/mcu_stm32h757/CM7", H757_COMMON],
            ["-DHYDRA_PLATFORM_H757", "-DHYDRA_SDRAM_FMC=1", "-DHYDRA_SDRAM_FMC_PINS=1", "-DHYDRA_SDRAM_BANK2_ENABLED=1", "-DTEST_CASE=2"],
            sources=("src/mcu_stm32h757/CM7/SdramFmc.c",),
            **GNU,
        )
    )
    cases.append(_t("pin_hash_cfg host logic tests passed", "host_tests_pin_hash_cfg", "test_pin_hash_cfg", [H757_COMMON]))
    cases.append(_t("hash_hmac host logic tests passed", "host_tests_hash_hmac", "test_hash_hmac", [H757_COMMON]))
    cases.append(
        _t(
            "hash_cm7 host logic tests passed (starting_values)",
            "host_tests_hash_cm7_starting_values",
            "test_hash_cm7",
            ["tests/stubs/h7hash", "src/mcu_stm32h757/CM7", H757_COMMON],
            ["-DHYDRA_PIN_HASH_CM7=1", "-DTEST_CASE=1"],
            sources=("src/mcu_stm32h757/CM7/HashCm7.c",),
        )
    )
    cases.append(
        _t(
            "hash_cm7 host logic tests passed (bad_numbers)",
            "host_tests_hash_cm7_bad_numbers",
            "test_hash_cm7",
            ["tests/stubs/h7hash", "src/mcu_stm32h757/CM7", H757_COMMON],
            ["-DHYDRA_PIN_HASH_CM7=1", "-DTEST_CASE=2", "-DPHC_SPIN_LIMIT=0"],
            sources=("src/mcu_stm32h757/CM7/HashCm7.c",),
        )
    )
    cases.append(
        _t(
            "ui_pin_hw_hmac host logic tests passed",
            "host_tests_ui_pin_hw_hmac",
            "test_ui_pin_hw_hmac",
            ["src/ui_h757/core"],
            ["-DUI_PIN_HW_HMAC"],
            sources=("src/ui_h757/core/ui_pin.c",),
        )
    )
    cases.append(
        _t(
            "pin_bench_cm7 host logic tests passed",
            "host_tests_pin_bench_cm7",
            "test_pin_bench_cm7",
            ["tests/stubs/h7dwt", "src/mcu_stm32h757/CM7", H757_COMMON, "src/ui_h757/core"],
            ["-DHYDRA_PIN_BENCH_CM7=1"],
            sources=("src/mcu_stm32h757/CM7/PinBenchCm7.c", "src/ui_h757/core/ui_pin.c"),
        )
    )
    cases.append(
        _t(
            "boot_spi_master_driver host logic tests passed (starting_values)",
            "host_tests_boot_spi_master_driver_starting_values",
            "test_boot_spi_master_driver",
            ["tests/stubs/h7bootspi", "src/mcu_stm32h757/CM7/boot", H757_COMMON],
            ["-DHYDRA_BOOT_SPI_MASTER=1", "-DTEST_CASE=1"],
            sources=("src/mcu_stm32h757/CM7/boot/BootSpiMaster.c",),
            **GNU,
        )
    )
    cases.append(
        _t(
            "boot_spi_master_driver host logic tests passed (ready_wired)",
            "host_tests_boot_spi_master_driver_ready_wired",
            "test_boot_spi_master_driver",
            ["tests/stubs/h7bootspi", "src/mcu_stm32h757/CM7/boot", H757_COMMON],
            ["-DHYDRA_BOOT_SPI_MASTER=1", "-DTEST_CASE=2", "-DBSMC_READY_KNOWN=1", "-DBSMC_READY_PORT=6", "-DBSMC_READY_PIN=10"],
            sources=("src/mcu_stm32h757/CM7/boot/BootSpiMaster.c",),
            **GNU,
        )
    )
    cases.append(
        _t(
            "boot_spi_master_driver host logic tests passed (init_fails)",
            "host_tests_boot_spi_master_driver_init_fails",
            "test_boot_spi_master_driver",
            ["tests/stubs/h7bootspi", "src/mcu_stm32h757/CM7/boot", H757_COMMON],
            ["-DHYDRA_BOOT_SPI_MASTER=1", "-DTEST_CASE=3"],
            sources=("src/mcu_stm32h757/CM7/boot/BootSpiMaster.c",),
            **GNU,
        )
    )
    cases.append(
        _t(
            "boot_spi_master_driver host logic tests passed (bad_numbers)",
            "host_tests_boot_spi_master_driver_bad_numbers",
            "test_boot_spi_master_driver",
            ["tests/stubs/h7bootspi", "src/mcu_stm32h757/CM7/boot", H757_COMMON],
            ["-DHYDRA_BOOT_SPI_MASTER=1", "-DTEST_CASE=4", "-DBSMC_PRESCALER=3"],
            sources=("src/mcu_stm32h757/CM7/boot/BootSpiMaster.c",),
            **GNU,
        )
    )
    cases.append(_t("nor_update_flow host logic tests passed", "host_tests_nor_update_flow", "test_nor_update_flow", [H757_COMMON]))
    cases.append(
        _t(
            "fram_i2c4 host logic tests passed",
            "host_tests_fram_i2c4",
            "test_fram_i2c4",
            ["tests/stubs/h7i2c4", "src/mcu_stm32h757/CM7", "src/mcu_stm32h757/CM4", H757_COMMON],
            ["-DHYDRA_FRAM_I2C4_CM7=1"],
            sources=("src/mcu_stm32h757/CM7/FramI2c4.c",),
        )
    )
    for n in (0, 1):
        cases.append(
            _t(
                f"fram_node host logic tests passed (switch {n})",
                f"host_tests_fram_node_{n}",
                "test_fram_node",
                [CM4],
                [f"-DHYDRA_FRAM_ERASE={n}", f"-DFRAM_TEST_SWITCH={n}"],
            )
        )
    cases.append(
        _t(
            "fram_node host logic tests passed (self-test journal)",
            "host_tests_fram_node_journal",
            "test_fram_node",
            [CM4],
            ["-DHYDRA_FRAM_ERASE=1", "-DFRAM_TEST_SWITCH=1", "-DHYDRA_FRAM_SELFTEST_JOURNAL=1"],
        )
    )
    cases.append(_t("fram_i2c host logic tests passed", "host_tests_fram_i2c", "test_fram_i2c", [CM4]))
    cases.append(_t("boot_rng host logic tests passed", "host_tests_boot_rng", "test_boot_rng", [G474_BOOT]))
    cases.append(_t("app_alive host logic tests passed", "host_tests_app_alive", "test_app_alive", [CM4]))
    cases.append(_t("slot_scan_master host logic tests passed", "host_tests_slot_scan_master", "test_slot_scan_master", ["tests", G474_BOOT, CM4]))
    cases.append(_t("slot_scan_sweep host logic tests passed", "host_tests_slot_scan_sweep", "test_slot_scan_sweep", ["tests", CM4]))
    cases.append(_t("estop_input host logic tests passed", "host_tests_estop_input", "test_estop_input", [G474]))
    cases.append(_t("estop_announce host logic tests passed (switch off)", "host_tests_estop_announce_off", "test_estop_announce", [G474]))
    cases.append(_t("estop_announce host logic tests passed (switch on)", "host_tests_estop_announce_on", "test_estop_announce", [G474], ["-DHYDRA_ESTOP_MASTER_ANNOUNCE=1"]))
    cases.append(_t("estop_announce host logic tests passed (kinematic brain, switch off)", "host_tests_estop_announce_cm4_off", "test_estop_announce", [CM4]))
    cases.append(_t("estop_announce host logic tests passed (kinematic brain, switch on)", "host_tests_estop_announce_cm4_on", "test_estop_announce", [CM4], ["-DHYDRA_ESTOP_MASTER_ANNOUNCE=1"]))
    return cases


def bootloader_cases(root: str) -> list[Case]:
    """The tests of the bootloaders, which need the object of the vendored TweetNaCl (compiled before them, see `run_host_tests`)."""
    cases: list[Case] = []
    stubs = ("tests/stubs", G474_BOOT, "tests")
    cases.append(
        _t(
            "G474 bootloader SHA-256, Ed25519, CRC32, flash and metadata log host logic tests passed",
            "host_tests_bootloader_g474",
            "test_bootloader_g474_host",
            stubs,
            [],
            sources=(TWEETNACL, f"{G474_BOOT}/update_signature.c"),
            rerun_on_failure=True,
            **GNU,
        )
    )
    cases.append(
        _t(
            "G474 bootloader flash and metadata log host logic tests passed with the common flash layer (HYDRA_FLASH_LAYER=1)",
            "host_tests_bootloader_g474_flash_layer",
            "test_bootloader_g474_host",
            stubs,
            ["-DHYDRA_FLASH_LAYER=1"],
            sources=(TWEETNACL, f"{G474_BOOT}/update_signature.c"),
            rerun_on_failure=True,
            **GNU,
        )
    )
    for core in ("CM4", "CM7"):
        cases.append(
            _t(
                f"H745 {core} bootloader sector erase, CRC32 and SHA-256 host logic tests passed",
                f"host_tests_bootloader_h745_{core}",
                "test_bootloader_h745_host",
                ("tests/stubs", f"src/mcu_stm32h757/{core}/boot"),
                [f"-DHYDRA_TEST_{core}", "-DHYDRA_META_AB=0"],
                rerun_on_failure=True,
                **GNU,
            )
        )
    for core in ("CM4", "CM7"):
        cases.append(
            _t(
                f"H745 {core} bootloader sector erase through the common flash layer (HYDRA_FLASH_LAYER=1), CRC32 and SHA-256 host logic tests passed",
                f"host_tests_bootloader_h745_{core}_flash_layer",
                "test_bootloader_h745_host",
                ("tests/stubs", f"src/mcu_stm32h757/{core}/boot"),
                [f"-DHYDRA_TEST_{core}", "-DHYDRA_FLASH_LAYER=1", "-DHYDRA_META_AB=0"],
                rerun_on_failure=True,
                **GNU,
            )
        )
    for core in ("CM4", "CM7"):
        for layer in (False, True):
            for two_sectors in (False, True):
                cases.append(
                    _t(
                        f"H745 {core} bootloader flash write, region copy and metadata log host logic tests passed"
                        + (" through the common flash layer (HYDRA_FLASH_LAYER=1)" if layer else "")
                        + (" with the metadata log in two sectors (HYDRA_META_AB=1)" if two_sectors else ""),
                        f"host_tests_bootloader_h745_{core}_flash_ops" + ("_flash_layer" if layer else "") + ("_meta_ab" if two_sectors else ""),
                        "test_bootloader_h745_flash_host",
                        ("tests/stubs", f"src/mcu_stm32h757/{core}/boot"),
                        [f"-DHYDRA_TEST_{core}"] + (["-DHYDRA_FLASH_LAYER=1"] if layer else []) + (["-DHYDRA_META_AB=1"] if two_sectors else ["-DHYDRA_META_AB=0"]),
                        rerun_on_failure=True,
                        **GNU,
                    )
                )
    for core in ("CM4", "CM7"):
        for two_sectors in (0, 1):
            cases.append(
                _t(
                    f"H745 {core} metadata log with unreadable flash host logic tests passed (HYDRA_META_AB={two_sectors})",
                    f"host_tests_flash_ecc_{core}_{two_sectors}",
                    "test_flash_ecc",
                    ("tests/stubs", f"src/mcu_stm32h757/{core}/boot"),
                    ["-DFLASH_ECC_TEST_HOOKS", f"-DHYDRA_META_AB={two_sectors}"],
                    rerun_on_failure=True,
                    **GNU,
                )
            )
    for core in ("CM4", "CM7"):
        cases.append(
            _t(
                f"H745 {core} bootloader update flow host logic tests passed",
                f"host_tests_bootloader_h745_{core}_update",
                "test_bootloader_h745_update_host",
                ("tests/stubs/h7protocol", f"src/mcu_stm32h757/{core}/boot", H757_COMMON, f"src/mcu_stm32h757/{core}", "src/mcu_stm32h757", "tests"),
                [f"-DHYDRA_TEST_{core}"],
                sources=(f"src/mcu_stm32h757/{core}/boot/bootloader_crypto.c",),
                rerun_on_failure=True,
                **GNU,
            )
        )
    cases.append(  # the H757: the CM4 has no bus of its own and answers through the mailbox
        _t(
            "H745 CM4 bootloader update flow host logic tests passed with the H757 platform profile",
            "host_tests_bootloader_h745_CM4_update_h757",
            "test_bootloader_h745_update_host",
            ("tests/stubs/h7protocol", "src/mcu_stm32h757/CM4/boot", H757_COMMON, "src/mcu_stm32h757/CM4", "src/mcu_stm32h757", "tests"),
            ["-DHYDRA_TEST_CM4", "-DHYDRA_PLATFORM_H757"],
            sources=("src/mcu_stm32h757/CM4/boot/bootloader_crypto.c",),
            rerun_on_failure=True,
            **GNU,
        )
    )
    cases.append(  # the CM7 feeds the CM4 bootloader through the mailbox (the H757)
        _t(
            "CM4 relay host logic tests passed (the CM7 gateway and the CM4 bootloader together)",
            "host_tests_cm4_relay",
            "test_cm4_relay_host",
            ("tests/stubs/h7protocol", CM4_BOOT, H757_COMMON, CM4, "src/mcu_stm32h757", "tests"),
            ["-DHYDRA_PLATFORM_H757", "-pthread"],
            sources=("src/mcu_stm32h757/CM4/boot/bootloader_crypto.c",),
            rerun_on_failure=True,
            **GNU,
        )
    )
    for d in BOOT_DIRS:
        for test in ("test_image_header", "test_update_verify", "test_format2_decision"):
            cases.append(
                _t(
                    f"{test} host logic tests passed for {root}/{d}",
                    f"host_tests_{test}",
                    test,
                    (d, "tests"),
                    [],
                    extra=("-Werror",),
                    rerun_on_failure=True,
                )
            )
    for d in BOOT_DIRS:
        for flavour in ("HYDRA_TRUST_DEV", "HYDRA_TEST_RELEASE"):
            cases.append(
                _t(
                    f"trust table host tests passed ({flavour}) for {root}/{d}",
                    "host_tests_trust",
                    "test_bootloader_trust",
                    (d, "tests"),
                    [f"-D{flavour}"],
                    sources=(f"{d}/bootloader_trust.c", TWEETNACL),
                    rerun_on_failure=True,
                )
            )
    update_includes = ("tests/stubs/protocol", G474, G474_BOOT, "tests")
    cases.append(
        _t(
            "G474 bootloader whole-update host tests passed",
            "host_tests_bootloader_g474_update",
            "test_bootloader_g474_update_host",
            update_includes,
            [],
            sources=(TWEETNACL, f"{G474_BOOT}/update_signature.c"),
            **GNU,
        )
    )
    cases.append(
        _t(
            "G474 bootloader whole-update host tests passed with the common flash layer (HYDRA_FLASH_LAYER=1)",
            "host_tests_bootloader_g474_update_flash_layer",
            "test_bootloader_g474_update_host",
            update_includes,
            ["-DHYDRA_FLASH_LAYER=1"],
            sources=(TWEETNACL, f"{G474_BOOT}/update_signature.c"),
            **GNU,
        )
    )
    for gate in (0, 1):
        cases.append(
            _t(
                f"G474 bootloader read-back, validity and query host tests passed (read-out gate {gate})",
                f"host_tests_bootloader_g474_readback_gate{gate}",
                "test_bootloader_g474_readback_host",
                update_includes,
                [f"-DHYDRA_READBACK_GATE={gate}"],
                sources=(TWEETNACL, f"{G474_BOOT}/update_signature.c"),
                **GNU,
            )
        )
    return cases


def protocol_commands(root: str, cc: str) -> list[tuple[str, list[str]]]:
    """The two bootloader protocol sources that are only compiled for their syntax against the stand-in HAL."""
    out = []
    for core in ("CM4", "CM7"):
        command = [
            cc,
            "-std=gnu11",
            "-fsyntax-only",
            "-Wall",
            "-Wno-int-to-pointer-cast",
            f"-I{root}/tests/stubs/h7protocol",
            f"-I{root}/src/mcu_stm32h757/{core}/boot",
            f"-I{root}/src/mcu_stm32h757/Common",
            f"-I{root}/src/mcu_stm32h757/{core}",
            f"-I{root}/src/mcu_stm32h757",
            f"-I{root}/tests",
            f"{root}/src/mcu_stm32h757/{core}/boot/bootloader_protocol.c",
        ]
        out.append((f"H745 {core} bootloader protocol source compiles against the stand-in HAL", command))
    return out + protocol_nor_commands(root, cc) + protocol_spi_master_commands(root, cc)


def protocol_nor_commands(root: str, cc: str) -> list[tuple[str, list[str]]]:
    """The long-slot build of the CM7 bootloader (the staging and the copy in the NOR, off as it ships), compiled for its syntax only: the protocol source and the part that touches the board."""
    out = []
    for source in ("bootloader_protocol.c", "bootloader_nor.c"):
        command = [
            cc,
            "-std=gnu11",
            "-fsyntax-only",
            "-Wall",
            "-Wextra",
            "-Wno-int-to-pointer-cast",
            "-DHYDRA_PLATFORM_H757",
            "-DHYDRA_APP_SLOT_768K=1",
            "-DHYDRA_NOR_BACKUP=1",
            "-DHYDRA_NOR_SPI5=1",
            f"-I{root}/tests/stubs/h7protocol",
            f"-I{root}/src/mcu_stm32h757/CM7/boot",
            f"-I{root}/src/mcu_stm32h757/Common",
            f"-I{root}/src/mcu_stm32h757/CM7",
            f"-I{root}/src/mcu_stm32h757",
            f"-I{root}/tests",
            f"{root}/src/mcu_stm32h757/CM7/boot/{source}",
        ]
        out.append((f"CM7 long-slot bootloader source {source} (staging in the NOR) compiles against the stand-in HAL", command))
    return out


def protocol_spi_master_commands(root: str, cc: str) -> list[tuple[str, list[str]]]:
    """The CM7 bootloader with the bootloader as SPI master compiled in (the default of the H757 profile): the protocol source, which includes the staging and the verification of the mode, compiled for its syntax only."""
    command = [
        cc,
        "-std=gnu11",
        "-fsyntax-only",
        "-Wall",
        "-Wextra",
        "-Wno-int-to-pointer-cast",
        "-DHYDRA_BOOT_SPI_MASTER=1",
        f"-I{root}/tests/stubs/h7protocol",
        f"-I{root}/src/mcu_stm32h757/CM7/boot",
        f"-I{root}/src/mcu_stm32h757/Common",
        f"-I{root}/src/mcu_stm32h757/CM7",
        f"-I{root}/src/mcu_stm32h757",
        f"-I{root}/tests",
        f"{root}/src/mcu_stm32h757/CM7/boot/bootloader_protocol.c",
    ]
    return [("CM7 bootloader protocol source with the SPI master mode (staging and verification of the image from the host) compiles against the stand-in HAL", command)]


# =============================================================================
# Stage 2: the compilation and linking of the three boards (steps 2 to 10b)
# =============================================================================

G4_HAL_REPO = "https://github.com/STMicroelectronics/stm32g4xx_hal_driver.git"
G4_HAL_TAG = "v1.2.7"
G4_CMSIS_DEVICE_REPO = "https://github.com/STMicroelectronics/cmsis_device_g4.git"
G4_CMSIS_DEVICE_TAG = "v1.2.6"
CMSIS_CORE_REPO = "https://github.com/STMicroelectronics/cmsis_core.git"
CMSIS_CORE_TAG = "v5.9.0_20250520"
H7_HAL_REPO = "https://github.com/STMicroelectronics/stm32h7xx_hal_driver.git"
H7_HAL_TAG = "v1.11.6"
H7_CMSIS_DEVICE_REPO = "https://github.com/STMicroelectronics/cmsis_device_h7.git"
H7_CMSIS_DEVICE_TAG = "v1.10.7"
FREERTOS_REPO = "https://github.com/FreeRTOS/FreeRTOS-Kernel.git"
FREERTOS_TAG = "V11.3.0"

FREERTOS_COMMON_SOURCES = ("tasks.c", "queue.c", "list.c", "timers.c", "event_groups.c")
HAL_MODULES_G4 = (
    "stm32g4xx_hal stm32g4xx_hal_cortex stm32g4xx_hal_gpio stm32g4xx_hal_rcc stm32g4xx_hal_rcc_ex stm32g4xx_hal_pwr stm32g4xx_hal_pwr_ex "
    "stm32g4xx_hal_flash stm32g4xx_hal_flash_ex stm32g4xx_hal_exti stm32g4xx_hal_fdcan stm32g4xx_hal_iwdg"
).split()
HAL_MODULES_H7 = (
    "stm32h7xx_hal stm32h7xx_hal_cortex stm32h7xx_hal_gpio stm32h7xx_hal_rcc stm32h7xx_hal_rcc_ex stm32h7xx_hal_pwr stm32h7xx_hal_pwr_ex "
    "stm32h7xx_hal_flash stm32h7xx_hal_flash_ex stm32h7xx_hal_exti stm32h7xx_hal_mdma stm32h7xx_hal_fdcan stm32h7xx_hal_iwdg stm32h7xx_hal_spi "
    "stm32h7xx_hal_hsem stm32h7xx_hal_i2c stm32h7xx_hal_i2c_ex"
).split()
OPTIMIZE = ["-O2", "-Wall", "-ffunction-sections", "-fdata-sections"]
LINK_NOISE = ("not implemented", "note: the message", "in function `_")

#: How a command's standard output is read (the size of a binary): returns the text.
Capture = Callable[[Sequence[str]], str]
#: How a link command is run: the output of the linker that is only noise is dropped from what is shown, the exit status is its own.
LinkRunner = Callable[[Sequence[str]], int]


def default_capture(command: Sequence[str]) -> str:
    try:
        return subprocess.run(list(command), capture_output=True, text=True, check=False).stdout
    except OSError:
        return ""


def default_link(command: Sequence[str]) -> int:
    try:
        result = subprocess.run(list(command), stderr=subprocess.PIPE, text=True, check=False)
    except OSError:
        return 127
    for line in result.stderr.splitlines(keepends=True):
        if not any(noise in line for noise in LINK_NOISE):
            sys.stderr.write(line)
    return result.returncode


def sh_glob(directory: str, pattern: str) -> list[str]:
    """The files of a folder that match a pattern, in the order the shell lists them in the C locale (by byte)."""
    if not os.path.isdir(directory):
        return []
    import fnmatch

    return sorted(f"{directory}/{name}" for name in os.listdir(directory) if fnmatch.fnmatchcase(name, pattern))


def newer(source: str, target: str) -> bool:
    """True if `source` was modified after `target` (the test `-nt` of the shell)."""
    return os.path.exists(source) and (not os.path.exists(target) or os.path.getmtime(source) > os.path.getmtime(target))


def get_version_macro(header: str, macro: str) -> str:
    try:
        text = open(header, encoding="utf-8", errors="replace").read()
    except OSError:
        return ""
    import re

    return "\n".join(re.findall(r"define[ \t]+" + re.escape(macro) + r"[ \t]+([0-9]+)", text))


class Stage2:
    """Steps 2 to 10b. `build` is the Build that carries the report and the way commands are run."""

    def __init__(self, build: "Build", target: str = "all") -> None:
        self.b = build
        self.r = build.report
        self.run = build.run
        self.root = build.root
        self.target = target
        self.build_dir = f"{self.root}/build"
        self.out = f"{self.build_dir}/firmware_staging"
        self.final = f"{self.root}/firmware"
        self.freertos = f"{self.build_dir}/vendor/freertos"
        self.trust_defs: list[str] = []
        self.extra_cflags = (build.env.get("HYDRA_EXTRA_CFLAGS") or "").split()

    # -- helpers ---------------------------------------------------------------------------------------------------

    def stop(self) -> None:
        self.b.stop()

    @staticmethod
    def makedirs(*paths: str) -> None:
        for path in paths:
            os.makedirs(path, exist_ok=True)

    def cp(self, source: str, destination: str) -> bool:
        try:
            if os.path.isdir(destination):
                destination = f"{destination}/{os.path.basename(source)}"
            shutil.copyfile(source, destination)
            return True
        except OSError as error:
            print(f"cp: cannot copy '{source}': {error}", file=sys.stderr)
            return False

    def cp_glob(self, directory: str, pattern: str, destination: str, quiet: bool = False) -> None:
        for source in sh_glob(directory, pattern):
            if os.path.isfile(source):
                try:
                    shutil.copyfile(source, f"{destination}/{os.path.basename(source)}")
                except OSError as error:
                    if not quiet:
                        print(f"cp: cannot copy '{source}': {error}", file=sys.stderr)

    def gcc(self, flags: Sequence[str], *rest: str) -> int:
        return self.run(["arm-none-eabi-gcc", *flags, *rest], False)

    def compiled(self, what: str, flags: Sequence[str], *rest: str) -> None:
        """One unit of the firmware. Whatever fails to compile stops the build: a link would otherwise take the object left by an earlier one."""
        if self.gcc(flags, *rest) != 0:
            self.finish_failure(f"{what} failed to compile - see errors above")

    def component_version(self, header: str, prefix: str, label: str) -> None:
        parts = [get_version_macro(header, f"{prefix}_{part}") for part in ("MAJOR", "MINOR", "PATCH")]
        self.r.ok(f"{label} is at v{'.'.join(parts)} (source unchanged)")

    def version_tag(self, header: str, prefix: str) -> str:
        return "v" + ".".join(get_version_macro(header, f"{prefix}_{part}") for part in ("MAJOR", "MINOR", "PATCH"))

    def compile_dir(self, srcdir: str, outdir: str, cflags: Sequence[str], extra_inc: Sequence[str]) -> bool:
        for source in sh_glob(srcdir, "*.c"):
            name = os.path.basename(source)[:-2]
            if self.gcc(cflags, f"-I{srcdir}", *extra_inc, "-x", "c", "-c", source, "-o", f"{outdir}/{name}.o") != 0:
                return False
        return True

    def compile_freertos(self, cflags: Sequence[str], port_dir: str, objdir: str) -> bool:
        self.makedirs(objdir)
        include = f"-I{self.freertos}/include"
        for name in FREERTOS_COMMON_SOURCES:
            obj = f"{objdir}/{name}.o"
            if not os.path.isfile(obj) or newer(f"{self.freertos}/{name}", obj):
                if self.gcc(cflags, include, f"-I{port_dir}", "-x", "c", "-c", f"{self.freertos}/{name}", "-o", obj) != 0:
                    return False
        if self.gcc(cflags, include, f"-I{port_dir}", "-x", "c", "-c", f"{port_dir}/port.c", "-o", f"{objdir}/port.o") != 0:
            return False
        if self.gcc(cflags, include, f"-I{port_dir}", "-x", "c", "-c", f"{self.freertos}/portable/MemMang/heap_4.c", "-o", f"{objdir}/heap_4.o") != 0:
            return False
        return True

    def build_bin_hex(self, elf: str) -> None:
        stem = elf[: -len(".elf")] if elf.endswith(".elf") else elf
        for kind, extension in (("binary", "bin"), ("ihex", "hex")):
            image = f"{stem}.{extension}"
            if os.path.isfile(image):
                os.remove(image)
            if self.run(["arm-none-eabi-objcopy", "-O", kind, elf, image], False) != 0:
                self.finish_failure(f"{os.path.basename(image)} could not be made from the linked program - see errors above")

    def text_size(self, elf: str) -> str:
        lines = [line for line in self.b.capture(["arm-none-eabi-size", elf]).splitlines() if line.strip()]
        return lines[-1].split()[0] if lines and lines[-1].split() else ""

    def stage(self, source_dir: str, name: str) -> None:
        for extension in ("elf", "bin", "hex"):
            self.cp(f"{source_dir}/{name}.{extension}", self.out)

    def link(self, ldflags: Sequence[str], script: str, objects: Sequence[str], elf: str) -> bool:
        return self.b.link([ "arm-none-eabi-gcc", *ldflags, f"-T{script}", *objects, "-o", elf]) == 0

    def finish_failure(self, text: str) -> None:
        self.r.fail(text)
        self.stop()

    def fetch(self, label: str, url: str, tag: str, destination: str, cached: str, announce: str, passed: str, sparse: bool = False) -> None:
        if not os.path.isdir(destination):
            print(announce)
            if sparse:
                self.run(["git", "-c", "safe.directory=*", "clone", "--depth", "1", "--filter=blob:none", "--no-checkout", "-q", "--branch", tag, url, destination], False)
                self.run(["git", "-C", destination, "-c", "safe.directory=*", "sparse-checkout", "init", "--no-cone"], False)
                os.makedirs(f"{destination}/.git/info", exist_ok=True)
                with open(f"{destination}/.git/info/sparse-checkout", "w", encoding="utf-8", newline="\n") as handle:
                    handle.write("/Core/Include/**\n")
                self.run(["git", "-C", destination, "-c", "safe.directory=*", "checkout", "-q"], False)
            else:
                self.run(["git", "-c", "safe.directory=*", "clone", "--depth", "1", "--branch", tag, "-q", url, destination], False)
            self.r.ok(passed)
        else:
            self.r.ok(cached)

    # -- the steps -------------------------------------------------------------------------------------------------

    def run_all(self) -> None:
        self.makedirs(self.out, self.final)
        for pattern in ("HYDRA_*.bin", "HYDRA_*.elf", "HYDRA_*.hex"):
            for path in sh_glob(self.out, pattern):
                os.remove(path)
        self.step2()
        if self.target in ("all", "g474"):
            self.step3()
            self.step4()
            self.step5()
            self.step6()
        if self.target in ("all", "h745"):
            self.step7()
            self.step8()
            self.step9()
            self.step10()
            self.step10b()
            if self.b.env.get("HYDRA_LONG_SLOT", "0") == "1":
                self.step10c()

    def step2(self) -> None:
        self.r.step("2. FreeRTOS kernel sources (shared by every application target - see docs/architecture.md)")
        self.fetch(
            "FreeRTOS",
            FREERTOS_REPO,
            FREERTOS_TAG,
            self.freertos,
            "FreeRTOS-Kernel already cached at build/vendor/freertos",
            f"Fetching FreeRTOS-Kernel ({FREERTOS_TAG})...",
            "FreeRTOS-Kernel fetched",
        )

    def assemble_includes(self, base: str, hal_prefix: str, device: str, core_header: str, label: str) -> None:
        """The copies that put the HAL, the CMSIS device headers and the CMSIS core headers in one tree (the lines after the fetches)."""
        vendor = f"{base}/vendor"
        hal_inc = f"{base}/common/HAL_Include"
        self.cp_glob(f"{vendor}/hal/Inc", "*.h", hal_inc, quiet=True)
        legacy = f"{vendor}/hal/Inc/Legacy"
        if os.path.isdir(legacy):
            shutil.copytree(legacy, f"{hal_inc}/Legacy", dirs_exist_ok=True)
        self.cp(f"{hal_inc}/{hal_prefix}_hal_conf_template.h", f"{hal_inc}/{hal_prefix}_hal_conf.h")
        self.cp_glob(f"{vendor}/hal/Src", "*.c", f"{base}/hal_src")
        self.cp_glob(f"{vendor}/{device}/Include", "*.h", f"{base}/common/CMSIS_Include")
        core_include = f"{vendor}/cmsis_core/Core/Include"
        if os.path.isdir(core_include):
            for entry in sorted(os.listdir(core_include)):
                path = f"{core_include}/{entry}"
                if os.path.isdir(path):
                    shutil.copytree(path, f"{base}/common/CMSIS_Include/{entry}", dirs_exist_ok=True)
                else:
                    shutil.copyfile(path, f"{base}/common/CMSIS_Include/{entry}")
        if os.path.isfile(f"{base}/common/CMSIS_Include/{core_header}") and os.path.isfile(f"{hal_inc}/{hal_prefix}_hal.h"):
            self.r.ok("HAL/CMSIS include tree assembled")
        else:
            self.r.fail(f"HAL/CMSIS include tree incomplete - check {label} manually")

    def step3(self) -> None:
        self.r.step("3. Robot Controller Board (STM32G474RET6) - ST HAL/CMSIS sources")
        g4 = f"{self.build_dir}/g474"
        self.makedirs(
            f"{g4}/vendor", f"{g4}/common/HAL_Include", f"{g4}/common/CMSIS_Include", f"{g4}/hal_src", f"{g4}/hal_obj", f"{g4}/app", f"{g4}/boot_obj",
            f"{g4}/app_obj", f"{g4}/freertos_obj",
        )
        self.fetch("hal", G4_HAL_REPO, G4_HAL_TAG, f"{g4}/vendor/hal", "HAL driver already cached at build/g474/vendor/hal", f"Fetching STM32G4xx HAL driver ({G4_HAL_TAG})...", "HAL driver fetched")
        self.fetch(
            "cmsis_device",
            G4_CMSIS_DEVICE_REPO,
            G4_CMSIS_DEVICE_TAG,
            f"{g4}/vendor/cmsis_device_g4",
            "CMSIS device (G4) already cached at build/g474/vendor/cmsis_device_g4",
            f"Fetching CMSIS device headers for G4 ({G4_CMSIS_DEVICE_TAG})...",
            "CMSIS device (G4) fetched",
        )
        self.fetch(
            "cmsis_core",
            CMSIS_CORE_REPO,
            CMSIS_CORE_TAG,
            f"{g4}/vendor/cmsis_core",
            "CMSIS core already cached at build/g474/vendor/cmsis_core",
            "Fetching generic ARM CMSIS Core headers (Include/ only, sparse)...",
            "CMSIS core fetched (Include/ only)",
            sparse=True,
        )
        self.assemble_includes(g4, "stm32g4xx", "cmsis_device_g4", "core_cm4.h", "build/g474/common/")

    def step4(self) -> None:
        r = self.r
        r.step("4. Robot Controller Board - common compiler flags and shared HAL objects")
        if self.b.env.get("HYDRA_UMC_RELEASE", "0") == "1":
            self.trust_defs = []
            r.ok("bootloaders are built with the release trust table (closed until the image-signing key is in docs/image_trust.json)")
        else:
            self.trust_defs = ["-DHYDRA_TRUST_DEV"]
            r.warn("bootloaders trust the DEVELOPMENT image key, whose seed is public: do not put these images on a board that anybody else can reach")
        g4 = f"{self.build_dir}/g474"
        self.g4 = g4
        self.cflags_g4 = [
            "-mcpu=cortex-m4", "-mthumb", "-mfpu=fpv4-sp-d16", "-mfloat-abi=hard", "-DSTM32G474xx", "-DUSE_HAL_DRIVER",
            f"-I{g4}/common/CMSIS_Include", f"-I{g4}/common/HAL_Include", *OPTIMIZE, *self.trust_defs, *self.extra_cflags,
        ]
        self.ld_g4 = ["-mcpu=cortex-m4", "-mthumb", "-mfpu=fpv4-sp-d16", "-mfloat-abi=hard", "-specs=nano.specs", "-specs=nosys.specs", "-Wl,--gc-sections"]
        self.cflags_g4_app = [*self.cflags_g4, f"-I{self.root}/src/mcu_stm32g474", f"-I{self.freertos}/include", f"-I{self.freertos}/portable/GCC/ARM_CM4F"]
        hal_ok = True
        for name in HAL_MODULES_G4:
            obj = f"{g4}/hal_obj/{name}.o"
            if not os.path.isfile(obj) or newer(f"{g4}/hal_src/{name}.c", obj):
                if self.gcc(self.cflags_g4, "-x", "c", "-c", f"{g4}/hal_src/{name}.c", "-o", obj) != 0:
                    hal_ok = False
        count = len(sh_glob(f"{g4}/hal_obj", "*.o"))
        if hal_ok and count >= 1:
            r.ok(f"{count} HAL modules compiled")
        else:
            self.finish_failure("one or more HAL modules failed to compile - see errors above")
        self.cp(f"{g4}/vendor/cmsis_device_g4/Source/Templates/gcc/startup_stm32g474xx.s", f"{g4}/app")
        self.cp(f"{g4}/vendor/cmsis_device_g4/Source/Templates/system_stm32g4xx.c", f"{g4}/app")
        self.compiled("startup_stm32g474xx.s", self.cflags_g4, "-x", "assembler-with-cpp", "-c", f"{g4}/app/startup_stm32g474xx.s", "-o", f"{g4}/app/startup.o")
        self.compiled("system_stm32g4xx.c", self.cflags_g4, "-x", "c", "-c", f"{g4}/app/system_stm32g4xx.c", "-o", f"{g4}/app/system_stm32g4xx.o")
        r.ok("startup + system files compiled")
        if self.compile_freertos(self.cflags_g4_app, f"{self.freertos}/portable/GCC/ARM_CM4F", f"{g4}/freertos_obj"):
            r.ok("FreeRTOS kernel (ARM_CM4F port) compiled for Robot Controller Board")
        else:
            self.finish_failure("FreeRTOS kernel failed to compile for Robot Controller Board - see errors above")

    def step5(self) -> None:
        r = self.r
        r.step("5. Robot Controller Board bootloader (src/mcu_stm32g474/boot/) - bare-metal CAN-OTA, no FreeRTOS")
        g4 = self.g4
        src = f"{self.root}/src/mcu_stm32g474/boot"
        header = f"{src}/bootloader_common.h"
        self.component_version(header, "BOOTLOADER_VERSION", "Robot Controller Board bootloader")
        for path in sh_glob(f"{g4}/boot_obj", "*.o"):
            os.remove(path)
        if self.compile_dir(src, f"{g4}/boot_obj", self.cflags_g4, [f"-I{self.root}/src/mcu_stm32g474"]):
            r.ok(f"bootloader_*.c compiled ({len(sh_glob(src, '*.c'))} files)")
        else:
            self.finish_failure("Robot Controller Board bootloader failed to compile - see errors above")
        name = f"HYDRA_RCB_BOOTLOADER_{self.version_tag(header, 'BOOTLOADER_VERSION')}"
        elf = f"{g4}/boot_obj/{name}.elf"
        objects = [f"{g4}/app/startup.o", f"{g4}/app/system_stm32g4xx.o", *sh_glob(f"{g4}/boot_obj", "*.o"), *sh_glob(f"{g4}/hal_obj", "*.o")]
        if not self.link(self.ld_g4, f"{src}/STM32G474RETx_BOOTLOADER.ld", objects, elf):
            self.finish_failure("Robot Controller Board bootloader: link failed - see errors above")
        self.build_bin_hex(elf)
        self.stage(f"{g4}/boot_obj", name)
        r.ok(f"{name}.bin/.hex/.elf built ({self.text_size(elf)} bytes text)")

    def step6(self) -> None:
        r = self.r
        r.step("6. Robot Controller Board application (src/mcu_stm32g474/) - FreeRTOS")
        g4 = self.g4
        src = f"{self.root}/src/mcu_stm32g474"
        header = f"{src}/boot/bootloader_common.h"
        self.component_version(header, "FIRMWARE_VERSION", "Robot Controller Board application")
        for path in sh_glob(f"{g4}/app_obj", "*.o"):
            os.remove(path)
        self.compiled("STM32G474RE_main.c", self.cflags_g4_app, f"-I{src}", "-x", "c", "-c", f"{src}/STM32G474RE_main.c", "-o", f"{g4}/app_obj/STM32G474RE_main.o")
        self.compiled("RobotControllerRelay.c", self.cflags_g4_app, f"-I{src}", f"-I{src}/boot", "-x", "c", "-c", f"{src}/RobotControllerRelay.c", "-o", f"{g4}/app_obj/RobotControllerRelay.o")
        self.makedirs(f"{g4}/app_check")
        switches = ["-DHYDRA_HEALTH_FRAME=1", "-DHYDRA_INIT_FAULT_LATCH=1", "-DHYDRA_BOOT_REPORT=1", "-DHYDRA_FDCAN_KERNEL_CLOCK_EXPLICIT=1"]
        if self.gcc(
            self.cflags_g4_app, *switches, f"-I{src}", f"-I{src}/boot", "-x", "c", "-c", f"{src}/RobotControllerRelay.c",
            "-o", f"{g4}/app_check/RobotControllerRelay_all_switches.o",
        ) == 0:
            r.ok("RobotControllerRelay.c compiles with the health frame, the init fault latch, the boot report and the explicit FDCAN clock on")
        else:
            self.finish_failure("RobotControllerRelay.c does not compile with those switches on")
        name = f"HYDRA_RCB_APP_{self.version_tag(header, 'FIRMWARE_VERSION')}"
        elf = f"{g4}/app_obj/{name}.elf"
        objects = [
            f"{g4}/app/startup.o", f"{g4}/app/system_stm32g4xx.o", *sh_glob(f"{g4}/app_obj", "*.o"), *sh_glob(f"{g4}/hal_obj", "*.o"),
            *sh_glob(f"{g4}/freertos_obj", "*.o"),
        ]
        if not self.link(self.ld_g4, f"{src}/STM32G474RETx_APP.ld", objects, elf):
            self.finish_failure("Robot Controller Board application: link failed - see errors above")
        self.build_bin_hex(elf)
        self.stage(f"{g4}/app_obj", name)
        r.ok(
            f"{name}.bin/.hex/.elf built ({self.text_size(elf)} bytes text) - real AXIS_STATUS responder + Tier 2/3 relay tunnel "
            "(RobotControllerRelay.c), still HSI clock/no real motion tasks"
        )

    def step7(self) -> None:
        self.r.step("7. Kinematic Brain (STM32H745ZIT6) - ST HAL/CMSIS sources")
        h7 = f"{self.build_dir}/h745"
        self.h7 = h7
        self.makedirs(
            f"{h7}/vendor", f"{h7}/common/HAL_Include", f"{h7}/common/CMSIS_Include", f"{h7}/hal_src", f"{h7}/hal_obj", f"{h7}/cm7", f"{h7}/cm4",
            f"{h7}/cm7_boot_obj", f"{h7}/cm7_app_obj", f"{h7}/cm4_boot_obj", f"{h7}/cm4_app_obj", f"{h7}/cm7_freertos_obj", f"{h7}/cm4_freertos_obj",
        )
        # nothing of an earlier build is linked: a unit that no longer compiles, or no longer exists, must not leave its object behind
        for folder in ("cm7_boot_obj", "cm7_app_obj", "cm4_boot_obj", "cm4_app_obj"):
            for pattern in ("*.o", "*.elf", "*.bin", "*.hex"):
                for path in sh_glob(f"{h7}/{folder}", pattern):
                    os.remove(path)
        self.fetch("hal", H7_HAL_REPO, H7_HAL_TAG, f"{h7}/vendor/hal", "HAL driver already cached at build/h745/vendor/hal", f"Fetching STM32H7xx HAL driver ({H7_HAL_TAG})...", "HAL driver fetched")
        self.fetch(
            "cmsis_device",
            H7_CMSIS_DEVICE_REPO,
            H7_CMSIS_DEVICE_TAG,
            f"{h7}/vendor/cmsis_device_h7",
            "CMSIS device (H7) already cached at build/h745/vendor/cmsis_device_h7",
            f"Fetching CMSIS device headers for H7 ({H7_CMSIS_DEVICE_TAG})...",
            "CMSIS device (H7) fetched",
        )
        self.fetch(
            "cmsis_core",
            CMSIS_CORE_REPO,
            CMSIS_CORE_TAG,
            f"{h7}/vendor/cmsis_core",
            "CMSIS core already cached at build/h745/vendor/cmsis_core",
            "Fetching generic ARM CMSIS Core headers (Include/ only, sparse)...",
            "CMSIS core fetched (Include/ only)",
            sparse=True,
        )
        self.assemble_includes(h7, "stm32h7xx", "cmsis_device_h7", "core_cm7.h", "build/h745/common/")

    def h7_flags(self, core: str) -> list[str]:
        h7 = self.h7
        if core == "CM7":
            cpu = ["-mcpu=cortex-m7", "-mthumb", "-mfpu=fpv5-d16", "-mfloat-abi=hard"]
        else:
            cpu = ["-mcpu=cortex-m4", "-mthumb", "-mfpu=fpv4-sp-d16", "-mfloat-abi=hard"]
        return [*cpu, "-DSTM32H757xx", f"-DCORE_{core}", f"-I{h7}/common/CMSIS_Include", f"-I{h7}/common/HAL_Include", *OPTIMIZE, *self.trust_defs, *self.extra_cflags]

    def step8(self) -> None:
        r = self.r
        r.step("8. Kinematic Brain - common compiler flags and shared HAL objects (per core)")
        h7 = self.h7
        if not self.trust_defs and self.b.env.get("HYDRA_UMC_RELEASE", "0") != "1":
            self.trust_defs = ["-DHYDRA_TRUST_DEV"]
        for core in ("CM7", "CM4"):
            flags = self.h7_flags(core)
            lower = core.lower()
            objdir = f"{h7}/hal_obj_{lower}"
            self.makedirs(objdir)
            hal_ok = True
            for name in HAL_MODULES_H7:
                obj = f"{objdir}/{name}.o"
                if not os.path.isfile(obj) or newer(f"{h7}/hal_src/{name}.c", obj):
                    if self.gcc(flags, "-x", "c", "-c", f"{h7}/hal_src/{name}.c", "-o", obj) != 0:
                        hal_ok = False
            count = len(sh_glob(objdir, "*.o"))
            if hal_ok and count >= 1:
                r.ok(f"{core}: {count} HAL modules compiled")
            else:
                self.finish_failure(f"{core}: one or more HAL modules failed to compile - see errors above")
            core_dir = f"{h7}/{lower}"
            self.cp(f"{h7}/vendor/cmsis_device_h7/Source/Templates/gcc/startup_stm32h757xx.s", core_dir)
            self.cp(f"{h7}/vendor/cmsis_device_h7/Source/Templates/system_stm32h7xx_dualcore_boot_cm4_cm7.c", f"{core_dir}/system_stm32h7xx.c")
            self.compiled(f"{core}: startup_stm32h757xx.s", flags, "-x", "assembler-with-cpp", "-c", f"{core_dir}/startup_stm32h757xx.s", "-o", f"{core_dir}/startup.o")
            self.compiled(f"{core}: system_stm32h7xx.c", flags, "-x", "c", "-c", f"{core_dir}/system_stm32h7xx.c", "-o", f"{core_dir}/system_stm32h7xx.o")
            r.ok(f"{core}: startup + system files compiled")
        self.cflags_cm7 = self.h7_flags("CM7")
        self.cflags_cm4 = self.h7_flags("CM4")
        self.ld_cm7 = ["-mcpu=cortex-m7", "-mthumb", "-mfpu=fpv5-d16", "-mfloat-abi=hard", "-specs=nano.specs", "-specs=nosys.specs", "-Wl,--gc-sections"]
        self.ld_cm4 = ["-mcpu=cortex-m4", "-mthumb", "-mfpu=fpv4-sp-d16", "-mfloat-abi=hard", "-specs=nano.specs", "-specs=nosys.specs", "-Wl,--gc-sections"]
        self.cflags_cm7_app = [*self.cflags_cm7, f"-I{self.root}/src/mcu_stm32h757/CM7", f"-I{self.root}/src/mcu_stm32h757/Common", f"-I{self.freertos}/include", f"-I{self.freertos}/portable/GCC/ARM_CM7/r0p1"]
        self.cflags_cm4_app = [*self.cflags_cm4, f"-I{self.root}/src/mcu_stm32h757/CM4", f"-I{self.freertos}/include", f"-I{self.freertos}/portable/GCC/ARM_CM4F"]
        if self.compile_freertos(self.cflags_cm7_app, f"{self.freertos}/portable/GCC/ARM_CM7/r0p1", f"{h7}/cm7_freertos_obj"):
            r.ok("FreeRTOS kernel (ARM_CM7/r0p1 port) compiled for CM7")
        else:
            self.finish_failure("FreeRTOS kernel failed to compile for CM7 - see errors above")
        if self.compile_freertos(self.cflags_cm4_app, f"{self.freertos}/portable/GCC/ARM_CM4F", f"{h7}/cm4_freertos_obj"):
            r.ok("FreeRTOS kernel (ARM_CM4F port) compiled for CM4")
        else:
            self.finish_failure("FreeRTOS kernel failed to compile for CM4 - see errors above")

    def step9(self) -> None:
        r = self.r
        r.step("9. Kinematic Brain CM7 bootloader (bare-metal CAN-OTA, mailbox-relayed) + application (FreeRTOS) - src/mcu_stm32h757/CM7/")
        h7 = self.h7
        src = f"{self.root}/src/mcu_stm32h757/CM7"
        self.common_inc = [f"-I{self.root}/src/mcu_stm32h757/Common"]
        header = f"{src}/boot/bootloader_common.h"
        self.component_version(header, "BOOTLOADER_VERSION", "Kinematic Brain CM7 bootloader")
        if self.compile_dir(f"{src}/boot", f"{h7}/cm7_boot_obj", self.cflags_cm7, self.common_inc):
            r.ok(f"CM7 bootloader_*.c compiled ({len(sh_glob(f'{src}/boot', '*.c'))} files)")
        else:
            self.finish_failure("CM7 bootloader failed to compile - see errors above")
        if not {"-DHYDRA_BOOT_SPI_MASTER=0", "-DHYDRA_DEFAULT_PLATFORM_H757=0"} & set(self.extra_cflags) and self.gcc(
            # with the SPI master mode (the default of the H757) this bootloader links the SPI driver, and the SPI module of the HAL calls the DMA module (to abort a transfer)
            self.cflags_cm7, "-x", "c", "-c", f"{h7}/hal_src/stm32h7xx_hal_dma.c", "-o", f"{h7}/cm7_boot_obj/stm32h7xx_hal_dma.o"
        ) != 0:
            self.finish_failure("the DMA module of the HAL does not compile - see errors above")
        name = f"HYDRA_KB_CM7_BOOTLOADER_{self.version_tag(header, 'BOOTLOADER_VERSION')}"
        elf = f"{h7}/cm7_boot_obj/{name}.elf"
        objects = [f"{h7}/cm7/startup.o", f"{h7}/cm7/system_stm32h7xx.o", *sh_glob(f"{h7}/cm7_boot_obj", "*.o"), *sh_glob(f"{h7}/hal_obj_cm7", "*.o")]
        if not self.link(self.ld_cm7, f"{src}/boot/STM32H757XIHx_CM7_BOOTLOADER.ld", objects, elf):
            self.finish_failure("CM7 bootloader: link failed - see errors above")
        self.build_bin_hex(elf)
        self.stage(f"{h7}/cm7_boot_obj", name)
        r.ok(f"{name}.bin/.hex/.elf built ({self.text_size(elf)} bytes text)")
        self.component_version(header, "FIRMWARE_VERSION", "Kinematic Brain CM7 application")
        self.compiled("STM32H757XI_CM7_main.c", self.cflags_cm7_app, f"-I{src}", "-x", "c", "-c", f"{src}/STM32H757XI_CM7_main.c", "-o", f"{h7}/cm7_app_obj/STM32H757XI_CM7_main.o")
        name = f"HYDRA_KB_CM7_APP_{self.version_tag(header, 'FIRMWARE_VERSION')}"
        elf = f"{h7}/cm7_app_obj/{name}.elf"
        objects = [
            f"{h7}/cm7/startup.o", f"{h7}/cm7/system_stm32h7xx.o", *sh_glob(f"{h7}/cm7_app_obj", "*.o"), *sh_glob(f"{h7}/hal_obj_cm7", "*.o"),
            *sh_glob(f"{h7}/cm7_freertos_obj", "*.o"),
        ]
        if not self.link(self.ld_cm7, f"{src}/STM32H757XIHx_CM7_APP.ld", objects, elf):
            self.finish_failure("CM7 application: link failed - see errors above")
        self.build_bin_hex(elf)
        self.stage(f"{h7}/cm7_app_obj", name)
        r.ok(f"{name}.bin/.hex/.elf built ({self.text_size(elf)} bytes text) - FreeRTOS GPIO-toggle smoke test")

    def step10(self) -> None:
        r = self.r
        r.step("10. Kinematic Brain CM4 bootloader (bare-metal CAN-OTA gateway: SPI1+FDCAN1+mailbox) + application (FreeRTOS) - src/mcu_stm32h757/CM4/")
        h7 = self.h7
        src = f"{self.root}/src/mcu_stm32h757/CM4"
        header = f"{src}/boot/bootloader_common.h"
        self.component_version(header, "BOOTLOADER_VERSION", "Kinematic Brain CM4 bootloader")
        if self.compile_dir(f"{src}/boot", f"{h7}/cm4_boot_obj", self.cflags_cm4, [*self.common_inc, f"-I{src}"]):
            r.ok(f"CM4 bootloader_*.c compiled ({len(sh_glob(f'{src}/boot', '*.c'))} files)")
        else:
            self.finish_failure("CM4 bootloader failed to compile - see errors above")
        name = f"HYDRA_KB_CM4_BOOTLOADER_{self.version_tag(header, 'BOOTLOADER_VERSION')}"
        elf = f"{h7}/cm4_boot_obj/{name}.elf"
        objects = [f"{h7}/cm4/startup.o", f"{h7}/cm4/system_stm32h7xx.o", *sh_glob(f"{h7}/cm4_boot_obj", "*.o"), *sh_glob(f"{h7}/hal_obj_cm4", "*.o")]
        if not self.link(self.ld_cm4, f"{src}/boot/STM32H757XIHx_CM4_BOOTLOADER.ld", objects, elf):
            self.finish_failure("CM4 bootloader: link failed - see errors above")
        self.build_bin_hex(elf)
        self.stage(f"{h7}/cm4_boot_obj", name)
        r.ok(f"{name}.bin/.hex/.elf built ({self.text_size(elf)} bytes text)")
        self.component_version(header, "FIRMWARE_VERSION", "Kinematic Brain CM4 application")
        app = self.cflags_cm4_app
        self.compiled("STM32H757XI_CM4_main.c", app, f"-I{src}", f"-I{src}/boot", "-x", "c", "-c", f"{src}/STM32H757XI_CM4_main.c", "-o", f"{h7}/cm4_app_obj/STM32H757XI_CM4_main.o")
        self.compiled("KinematicBrainCan.c", app, f"-I{src}", f"-I{src}/boot", *self.common_inc, "-x", "c", "-c", f"{src}/KinematicBrainCan.c", "-o", f"{h7}/cm4_app_obj/KinematicBrainCan.o")
        self.compiled("SpiApp.c", app, f"-I{src}", f"-I{src}/boot", "-x", "c", "-c", f"{src}/SpiApp.c", "-o", f"{h7}/cm4_app_obj/SpiApp.o")
        self.makedirs(f"{h7}/cm4_app_check")
        all_switches = [
            "-DHYDRA_SPI_SYSTEM=1", "-DHYDRA_SPI_STOP_COMMAND=1", "-DHYDRA_SPI_APP=1", "-DHYDRA_SPI_REQUIRE_CRC=1", "-DHYDRA_SPI_ZONES_HEARTBEAT=1",
            "-DHYDRA_SPI_SLOT_SCAN=1", "-DHYDRA_SPI_HEALTH=1",
        ]
        if self.gcc(app, *all_switches, f"-I{src}", f"-I{src}/boot", "-x", "c", "-c", f"{src}/SpiApp.c", "-o", f"{h7}/cm4_app_check/SpiApp_all_switches.o") == 0:
            r.ok("SpiApp.c compiles with every switch on (SPI service, stop command, seal, zones heartbeat, full slot scan, health of the boards)")
        else:
            self.finish_failure("SpiApp.c does not compile with every switch on")
        if self.gcc(app, "-DHYDRA_SPI_HEALTH=1", f"-I{src}", f"-I{src}/boot", *self.common_inc, "-x", "c", "-c", f"{src}/KinematicBrainCan.c", "-o", f"{h7}/cm4_app_check/KinematicBrainCan_health.o") == 0:
            r.ok("KinematicBrainCan.c compiles with the health of the boards on (the last health frame of each slot)")
        else:
            self.finish_failure("KinematicBrainCan.c does not compile with the health of the boards on")
        fram = ["-DHYDRA_SPI_SYSTEM=1", "-DHYDRA_SPI_APP=1", "-DHYDRA_FRAM_ERASE=1", "-DHYDRA_FRAM_I2C_TIMING=0x10000001"]
        if self.gcc(app, *fram, f"-I{src}", f"-I{src}/boot", "-x", "c", "-c", f"{src}/SpiApp.c", "-o", f"{h7}/cm4_app_check/SpiApp_fram.o") == 0:
            r.ok("SpiApp.c compiles with the F-RAM driver on (I2C4, FM24CL64B)")
        else:
            self.finish_failure("SpiApp.c does not compile with the F-RAM driver on")
        mailbox_server = [
            "-DHYDRA_PLATFORM_H757", "-DHYDRA_CM4_MAILBOX_SERVER=1", "-DHYDRA_ESTOP_LINE_CM4_PORT=GPIOK", "-DHYDRA_ESTOP_LINE_CM4_PIN=GPIO_PIN_0",
            "-DHYDRA_ESTOP_LINE_CM4_CLOCK_ENABLE=__HAL_RCC_GPIOK_CLK_ENABLE()",
        ]
        if self.gcc(app, *mailbox_server, f"-I{src}", f"-I{src}/boot", *self.common_inc, "-x", "c", "-c", f"{src}/IpcServer.c", "-o", f"{h7}/cm4_app_check/IpcServer.o") == 0:
            r.ok("IpcServer.c compiles with the mailbox server on (the CM4 as the backend of the CM7 gateway, with the line of the stop)")
        else:
            self.finish_failure("IpcServer.c does not compile with the mailbox server on")
        if self.gcc(
            app, *mailbox_server, f"-I{src}", f"-I{src}/boot", *self.common_inc, "-x", "c", "-c", f"{src}/STM32H757XI_CM4_main.c", "-o", f"{h7}/cm4_app_check/STM32H757XI_CM4_main_server.o"
        ) == 0:
            r.ok("the main of the CM4 compiles with the mailbox server on (no FDCAN1 task, no SPI service)")
        else:
            self.finish_failure("the main of the CM4 does not compile with the mailbox server on")
        name = f"HYDRA_KB_CM4_APP_{self.version_tag(header, 'FIRMWARE_VERSION')}"
        elf = f"{h7}/cm4_app_obj/{name}.elf"
        objects = [
            f"{h7}/cm4/startup.o", f"{h7}/cm4/system_stm32h7xx.o", *sh_glob(f"{h7}/cm4_app_obj", "*.o"), *sh_glob(f"{h7}/hal_obj_cm4", "*.o"),
            *sh_glob(f"{h7}/cm4_freertos_obj", "*.o"),
        ]
        if not self.link(self.ld_cm4, f"{src}/STM32H757XIHx_CM4_APP.ld", objects, elf):
            self.finish_failure("CM4 application: link failed - see errors above")
        self.build_bin_hex(elf)
        self.stage(f"{h7}/cm4_app_obj", name)
        r.ok(
            f"{name}.bin/.hex/.elf built ({self.text_size(elf)} bytes text) - real PLL1 clock config + real FDCAN1 STACK A + Tier 2/3 relay tunnel, "
            "still no CM7<->CM4 scheduler sync"
        )

    def promote_staged_firmware(self) -> None:
        """A firmware folder is one build set, never an accumulation of differently versioned binaries: the staged files replace the older
        versions of the same components, and anything else in the folder stays."""
        import re

        staged = [path for pattern in ("HYDRA_*.bin", "HYDRA_*.elf", "HYDRA_*.hex") for path in sh_glob(self.out, pattern)]
        for path in staged:
            prefix = re.sub(r"_v[0-9].*$", "", os.path.basename(path))
            for pattern in (f"{prefix}_v*.bin", f"{prefix}_v*.elf", f"{prefix}_v*.hex"):
                for old in sh_glob(self.final, pattern):
                    os.remove(old)
        for path in staged:
            shutil.copyfile(path, f"{self.final}/{os.path.basename(path)}")

    def step11(self) -> None:
        r = self.r
        r.step("11. Firmware manifest (firmware/firmware_manifest.json)")
        if r.failed == 0:
            self.promote_staged_firmware()
            r.ok("built firmware moved into firmware/")
        else:
            r.warn("build had failures: firmware/ was left as it was")
        # only meaningful once every component exists: a partial build would make generate_manifest.py look for the binaries of the other chip
        if self.target == "all" and self.b.env.get("HYDRA_UMC_CI", "0") != "1":
            if self.run(["python3", f"{self.root}/generate_manifest.py", self.root], False) == 0:
                r.ok("firmware_manifest.json regenerated - see it for exact versions/CRC32 of every component just built")
            else:
                r.fail("generate_manifest.py failed - see errors above")
        else:
            print("  (skipped - CI never rewrites the manifest; partial builds do not regenerate it either)")

    def summary(self) -> None:
        r = self.r
        r.step("Summary")
        r.out(f"{r.passed} passed, {r.warned} warnings, {r.failed} failed")
        r.out("")
        r.out(f"Output binaries are in: {self.final}/")
        r.out("")
        for line in (
            "Reminder: the CM4 and G474 _APP binaries now carry real FDCAN Tier",
            "0/1 traffic (STACK A master + AXIS_STATUS responder) and the real",
            "Tier 2/3 RELAY_SEND/RELAY_RECV tunnel end to end - CM7's own _APP",
            "and every board's real motion-control code (step/dir/en pulse",
            "generation, S-curve profiles) are still the FreeRTOS GPIO-toggle",
            "smoke test, not yet written. Every _BOOTLOADER binary IS the real",
            "CAN-OTA/SPI-OTA protocol (bare-metal, no FreeRTOS by design) - none",
            "of this is yet verified against real hardware. See each",
            "src/*/README.md and docs/architecture.md.",
        ):
            r.out(line)

    def step10c(self) -> None:
        """The long-slot variant of the CM7 (HYDRA_LONG_SLOT=1, off as it ships): the bootloader compiled with the 768 KB slot and the application linked with the 768 KB script.
        Nothing here touches the default set: the objects, the images and their sums are left in build/h745/<output_dir> and are never moved into firmware/."""
        r = self.r
        r.step("10c. Kinematic Brain CM7 long-slot variant (768 KB application slot, copy in the NOR; HYDRA_LONG_SLOT=1; nothing of the default set changes)")
        h7 = self.h7
        root = self.root
        cfg = long_slot_plan.load_config(Path(root) / "config" / "long_slot.cfg")
        out = f"{h7}/{cfg['output_dir']}"
        boot_obj = f"{out}/cm7_boot_obj"
        self.makedirs(boot_obj)
        src = f"{root}/src/mcu_stm32h757/CM7"
        header = f"{src}/boot/bootloader_common.h"
        flags = [*self.cflags_cm7, *long_slot_plan.compile_flags(cfg)]
        if self.compile_dir(f"{src}/boot", boot_obj, flags, [*self.common_inc, f"-I{src}"]) and self.gcc(
            flags, f"-I{src}", *self.common_inc, "-x", "c", "-c", f"{src}/NorSpi5.c", "-o", f"{boot_obj}/NorSpi5.o"
        ) == 0 and self.gcc(
            # the SPI module of the HAL calls the DMA module (to abort a transfer): only this variant links the SPI driver, so only it takes the DMA object
            self.cflags_cm7, "-x", "c", "-c", f"{h7}/hal_src/stm32h7xx_hal_dma.c", "-o", f"{boot_obj}/stm32h7xx_hal_dma.o"
        ) == 0:
            r.ok(f"CM7 bootloader sources compile for the long slot ({' '.join(long_slot_plan.compile_flags(cfg))})")
        else:
            self.finish_failure("CM7 bootloader sources do NOT compile for the long slot - see errors above")
        boot_name = long_slot_plan.image_name("BOOTLOADER", self.version_tag(header, "BOOTLOADER_VERSION"), cfg)
        boot_elf = f"{boot_obj}/{boot_name}.elf"
        objects = [f"{h7}/cm7/startup.o", f"{h7}/cm7/system_stm32h7xx.o", *sh_glob(boot_obj, "*.o"), *sh_glob(f"{h7}/hal_obj_cm7", "*.o")]
        if not self.link(self.ld_cm7, f"{src}/boot/STM32H757XIHx_CM7_BOOTLOADER.ld", objects, boot_elf):
            self.finish_failure("CM7 long-slot bootloader: link failed - see errors above")
        self.build_bin_hex(boot_elf)
        r.ok(f"{boot_name}.bin/.hex/.elf built ({self.text_size(boot_elf)} bytes text)")
        app_name = long_slot_plan.image_name("APP", self.version_tag(header, "FIRMWARE_VERSION"), cfg)
        app_obj = f"{out}/cm7_app_obj"
        self.makedirs(app_obj)
        app_elf = f"{app_obj}/{app_name}.elf"
        objects = [
            f"{h7}/cm7/startup.o", f"{h7}/cm7/system_stm32h7xx.o", *sh_glob(f"{h7}/cm7_app_obj", "*.o"), *sh_glob(f"{h7}/hal_obj_cm7", "*.o"),
            *sh_glob(f"{h7}/cm7_freertos_obj", "*.o"),
        ]
        if not self.link(self.ld_cm7, f"{root}/{cfg['linker']}", objects, app_elf):
            self.finish_failure("CM7 long-slot application: link failed - see errors above")
        self.build_bin_hex(app_elf)
        r.ok(f"{app_name}.bin/.hex/.elf built ({self.text_size(app_elf)} bytes text) - linked with the 768 KB script")
        if self.run(["python3", f"{root}/tools/long_slot_plan.py", "--root", root, "--link", boot_elf, app_elf], False) == 0:
            r.ok("long-slot sizes: the bootloader keeps its margin and the application with the interface fits the 768 KB slot (budget compared at link)")
        else:
            self.finish_failure("long-slot sizes do NOT fit - see the lines above")

    def step10b(self) -> None:
        r = self.r
        r.step("10b. Kinematic Brain bootloaders and CAN code compiled for the H757 platform (compile check only, nothing is linked or shipped)")
        h7 = self.h7
        root = self.root
        failed = False
        for core in ("CM7", "CM4"):
            obj = f"{h7}/{core.lower()}_boot_h757_check_obj"
            self.makedirs(obj)
            if core == "CM7":
                flags, include = self.cflags_cm7, list(self.common_inc)
            else:
                flags, include = self.cflags_cm4, [*self.common_inc, f"-I{root}/src/mcu_stm32h757/CM4"]
            if self.compile_dir(f"{root}/src/mcu_stm32h757/{core}/boot", obj, [*flags, "-DHYDRA_PLATFORM_H757"], include):
                r.ok(f"{core} bootloader sources compile for the H757 platform")
            else:
                r.fail(f"{core} bootloader sources do NOT compile for the H757 platform - see errors above")
                failed = True
        app_obj = f"{h7}/cm4_app_h757_check_obj"
        self.makedirs(app_obj)
        if self.gcc(
            self.cflags_cm4_app, "-DHYDRA_PLATFORM_H757", f"-I{root}/src/mcu_stm32h757/CM4", f"-I{root}/src/mcu_stm32h757/CM4/boot", *self.common_inc,
            "-x", "c", "-c", f"{root}/src/mcu_stm32h757/CM4/KinematicBrainCan.c", "-o", f"{app_obj}/KinematicBrainCan.o",
        ) == 0:
            r.ok("CM4 CAN application code compiles for the H757 platform")
        else:
            r.fail("CM4 CAN application code does NOT compile for the H757 platform - see errors above")
            failed = True
        link_obj = f"{h7}/cm7_host_link_h757_check_obj"
        self.makedirs(link_obj)
        if self.gcc(
            self.cflags_cm7, "-DHYDRA_PLATFORM_H757", "-DHYDRA_HOST_LINK_MASTER=1", f"-I{root}/src/mcu_stm32h757/CM7", f"-I{root}/src/mcu_stm32h757/CM4/boot",
            *self.common_inc, "-x", "c", "-c", f"{root}/src/mcu_stm32h757/CM7/HostLinkSpi3.c", "-o", f"{link_obj}/HostLinkSpi3.o",
        ) == 0:
            r.ok("CM7 driver of the host link (SPI3 master) compiles for the H757 platform")
        else:
            r.fail("CM7 driver of the host link (SPI3 master) does NOT compile for the H757 platform - see errors above")
            failed = True
        tmc_obj = f"{h7}/cm7_tmc_card_spi6_h757_check_obj"
        self.makedirs(tmc_obj)
        if self.gcc(
            self.cflags_cm7, "-DHYDRA_PLATFORM_H757", "-DHYDRA_TMC_CARD_SPI6=1", f"-I{root}/src/mcu_stm32h757/CM7", *self.common_inc,
            "-x", "c", "-c", f"{root}/src/mcu_stm32h757/CM7/TmcCardSpi6.c", "-o", f"{tmc_obj}/TmcCardSpi6.o",
        ) == 0:
            r.ok("CM7 driver of the TMC5160 cards (SPI6 master) compiles for the H757 platform")
        else:
            r.fail("CM7 driver of the TMC5160 cards (SPI6 master) does NOT compile for the H757 platform - see errors above")
            failed = True
        nor_obj = f"{h7}/cm7_nor_spi5_h757_check_obj"
        self.makedirs(nor_obj)
        if self.gcc(
            self.cflags_cm7, "-DHYDRA_PLATFORM_H757", "-DHYDRA_NOR_SPI5=1", f"-I{root}/src/mcu_stm32h757/CM7", *self.common_inc,
            "-x", "c", "-c", f"{root}/src/mcu_stm32h757/CM7/NorSpi5.c", "-o", f"{nor_obj}/NorSpi5.o",
        ) == 0:
            r.ok("CM7 driver of the NOR flash (SPI5 master) compiles for the H757 platform")
        else:
            r.fail("CM7 driver of the NOR flash (SPI5 master) does NOT compile for the H757 platform - see errors above")
            failed = True
        gw_obj = f"{h7}/cm7_gateway_fdcan1_h757_check_obj"
        self.makedirs(gw_obj)
        if self.gcc(
            self.cflags_cm7, "-DHYDRA_PLATFORM_H757", "-DHYDRA_GATEWAY_FDCAN1=1", f"-I{root}/src/mcu_stm32h757/CM7", *self.common_inc,
            "-x", "c", "-c", f"{root}/src/mcu_stm32h757/CM7/GatewayFdcan1.c", "-o", f"{gw_obj}/GatewayFdcan1.o",
        ) == 0:
            r.ok("CM7 binding of the stack tier of the gateway (FDCAN1) compiles for the H757 platform")
        else:
            r.fail("CM7 binding of the stack tier of the gateway (FDCAN1) does NOT compile for the H757 platform - see errors above")
            failed = True
        gf_obj = f"{h7}/cm7_gateway_fdcan2_h757_check_obj"
        self.makedirs(gf_obj)
        if self.gcc(
            self.cflags_cm7, "-DHYDRA_PLATFORM_H757", "-DHYDRA_GATEWAY_FDCAN2=1", f"-I{root}/src/mcu_stm32h757/CM7", *self.common_inc,
            "-x", "c", "-c", f"{root}/src/mcu_stm32h757/CM7/GatewayFdcan2.c", "-o", f"{gf_obj}/GatewayFdcan2.o",
        ) == 0:
            r.ok("CM7 binding of the field tier of the gateway (FDCAN2) compiles for the H757 platform")
        else:
            r.fail("CM7 binding of the field tier of the gateway (FDCAN2) does NOT compile for the H757 platform - see errors above")
            failed = True
        fs_obj = f"{h7}/cm7_fdcan1_start_h757_check_obj"
        self.makedirs(fs_obj)
        if self.gcc(
            self.cflags_cm7, "-DHYDRA_PLATFORM_H757", "-DHYDRA_FDCAN1_START=1", f"-I{root}/src/mcu_stm32h757/CM7", *self.common_inc,
            "-x", "c", "-c", f"{root}/src/mcu_stm32h757/CM7/Fdcan1Start.c", "-o", f"{fs_obj}/Fdcan1Start.o",
        ) == 0:
            r.ok("CM7 start-up of FDCAN1 compiles for the H757 platform")
        else:
            r.fail("CM7 start-up of FDCAN1 does NOT compile for the H757 platform - see errors above")
            failed = True
        ltdc_obj = f"{h7}/cm7_display_ltdc_h757_check_obj"
        self.makedirs(ltdc_obj)
        if self.gcc(
            self.cflags_cm7, "-DHYDRA_PLATFORM_H757", "-DHYDRA_DISPLAY_LTDC=1", f"-I{root}/src/mcu_stm32h757/CM7", *self.common_inc,
            "-x", "c", "-c", f"{root}/src/mcu_stm32h757/CM7/DisplayLtdc.c", "-o", f"{ltdc_obj}/DisplayLtdc.o",
        ) == 0:
            r.ok("CM7 driver of the display (LTDC and DMA2D) compiles for the H757 platform")
        else:
            r.fail("CM7 driver of the display (LTDC and DMA2D) does NOT compile for the H757 platform - see errors above")
            failed = True
        fr_obj = f"{h7}/cm7_fram_i2c4_h757_check_obj"
        self.makedirs(fr_obj)
        if self.gcc(
            self.cflags_cm7, "-DHYDRA_PLATFORM_H757", "-DHYDRA_FRAM_I2C4_CM7=1", f"-I{root}/src/mcu_stm32h757/CM7", f"-I{root}/src/mcu_stm32h757/CM4", *self.common_inc,
            "-x", "c", "-c", f"{root}/src/mcu_stm32h757/CM7/FramI2c4.c", "-o", f"{fr_obj}/FramI2c4.o",
        ) == 0:
            r.ok("CM7 bus of the F-RAM (I2C4) compiles for the H757 platform")
        else:
            r.fail("CM7 bus of the F-RAM (I2C4) does NOT compile for the H757 platform - see errors above")
            failed = True
        ib_obj = f"{h7}/cm7_i2c_buses_h757_check_obj"
        self.makedirs(ib_obj)
        if self.gcc(
            self.cflags_cm7, "-DHYDRA_PLATFORM_H757", "-DHYDRA_I2C_BUSES_CM7=1", f"-I{root}/src/mcu_stm32h757/CM7", *self.common_inc,
            "-x", "c", "-c", f"{root}/src/mcu_stm32h757/CM7/I2cBuses.c", "-o", f"{ib_obj}/I2cBuses.o",
        ) == 0:
            r.ok("CM7 buses I2C1 to I2C3 compile for the H757 platform")
        else:
            r.fail("CM7 buses I2C1 to I2C3 do NOT compile for the H757 platform - see errors above")
            failed = True
        dac_obj = f"{h7}/cm7_dac_out_h757_check_obj"
        self.makedirs(dac_obj)
        if self.gcc(
            self.cflags_cm7, "-DHYDRA_PLATFORM_H757", "-DHYDRA_DAC_CM7=1", f"-I{root}/src/mcu_stm32h757/CM7", *self.common_inc,
            "-x", "c", "-c", f"{root}/src/mcu_stm32h757/CM7/DacOut.c", "-o", f"{dac_obj}/DacOut.o",
        ) == 0:
            r.ok("CM7 analog outputs (DAC1) compiles for the H757 platform")
        else:
            r.fail("CM7 analog outputs (DAC1) does NOT compile for the H757 platform - see errors above")
            failed = True
        rcc_obj = f"{h7}/cm7_rcc_h757_check_obj"
        self.makedirs(rcc_obj)
        if self.gcc(
            self.cflags_cm7, "-DHYDRA_PLATFORM_H757", "-DHYDRA_RCC_CM7=1", f"-I{root}/src/mcu_stm32h757/CM7", *self.common_inc,
            "-x", "c", "-c", f"{root}/src/mcu_stm32h757/CM7/RccCm7.c", "-o", f"{rcc_obj}/RccCm7.o",
        ) == 0:
            r.ok("CM7 clock set-up registers (RCC) compile for the H757 platform")
        else:
            r.fail("CM7 clock set-up registers (RCC) do NOT compile for the H757 platform - see errors above")
            failed = True
        sdram_obj = f"{h7}/cm7_sdram_fmc_h757_check_obj"
        self.makedirs(sdram_obj)
        if self.gcc(
            self.cflags_cm7, "-DHYDRA_PLATFORM_H757", "-DHYDRA_SDRAM_FMC=1", f"-I{root}/src/mcu_stm32h757/CM7", *self.common_inc,
            "-x", "c", "-c", f"{root}/src/mcu_stm32h757/CM7/SdramFmc.c", "-o", f"{sdram_obj}/SdramFmc.o",
        ) == 0:
            r.ok("CM7 SDRAM driver (FMC) compiles for the H757 platform")
        else:
            r.fail("CM7 SDRAM driver (FMC) does NOT compile for the H757 platform - see errors above")
            failed = True
        main_obj = f"{h7}/cm7_main_bringup_check_obj"
        self.makedirs(main_obj)
        if self.gcc(
            self.cflags_cm7_app, "-DHYDRA_PLATFORM_H757", "-DHYDRA_CM7_BRINGUP=1", "-DHYDRA_RCC_CM7=1", "-DHYDRA_SDRAM_FMC=1", f"-I{root}/src/mcu_stm32h757/CM7", "-x", "c", "-c",
            f"{root}/src/mcu_stm32h757/CM7/STM32H757XI_CM7_main.c", "-o", f"{main_obj}/main.o",
        ) == 0:
            r.ok("CM7 main compiles with the start-up on and the tick at the clock of the tree")
        else:
            r.fail("CM7 main does NOT compile with the start-up on - see errors above")
            failed = True
        bring_obj = f"{h7}/cm7_bringup_h757_check_obj"
        self.makedirs(bring_obj)
        if self.gcc(
            self.cflags_cm7, "-DHYDRA_PLATFORM_H757", "-DHYDRA_CM7_BRINGUP=1", "-DHYDRA_RCC_CM7=1", "-DHYDRA_SDRAM_FMC=1", f"-I{root}/src/mcu_stm32h757/CM7", *self.common_inc,
            "-x", "c", "-c", f"{root}/src/mcu_stm32h757/CM7/Cm7Bringup.c", "-o", f"{bring_obj}/Cm7Bringup.o",
        ) == 0:
            r.ok("CM7 list of start-up stages compiles for the H757 platform")
        else:
            r.fail("CM7 list of start-up stages does NOT compile for the H757 platform - see errors above")
            failed = True
        busl_obj = f"{h7}/cm7_bringup_buses_h757_check_obj"
        self.makedirs(busl_obj)
        if self.gcc(
            self.cflags_cm7, "-DHYDRA_PLATFORM_H757", "-DHYDRA_CM7_BRINGUP=1", "-DHYDRA_RCC_CM7=1", "-DHYDRA_SDRAM_FMC=1", "-DHYDRA_FDCAN1_START=1", "-DHYDRA_FRAM_I2C4_CM7=1",
            f"-I{root}/src/mcu_stm32h757/CM7", f"-I{root}/src/mcu_stm32h757/CM4", *self.common_inc,
            "-x", "c", "-c", f"{root}/src/mcu_stm32h757/CM7/Cm7Bringup.c", "-o", f"{busl_obj}/Cm7Bringup.o",
        ) == 0:
            r.ok("CM7 list of start-up stages with the stack bus and the F-RAM bus compiles for the H757 platform")
        else:
            r.fail("CM7 list of start-up stages with the stack bus and the F-RAM bus does NOT compile for the H757 platform - see errors above")
            failed = True
        alls_obj = f"{h7}/cm7_bringup_stages_h757_check_obj"
        self.makedirs(alls_obj)
        if self.gcc(
            self.cflags_cm7, "-DHYDRA_PLATFORM_H757", "-DHYDRA_CM7_BRINGUP=1", "-DHYDRA_RCC_CM7=1", "-DHYDRA_SDRAM_FMC=1", "-DHYDRA_ADC_CM7=1", "-DHYDRA_DAC_CM7=1", "-DHYDRA_I2C_BUSES_CM7=1",
            "-DHYDRA_TMC_CARD_SPI6=1", "-DHYDRA_USB_HOST_CM7=1", "-DHYDRA_DSI_HOST=1", "-DHYDRA_PIN_HASH_CM7=1", "-DHYDRA_PIN_BENCH_CM7=1",
            f"-I{root}/src/mcu_stm32h757/CM7", *self.common_inc,
            "-x", "c", "-c", f"{root}/src/mcu_stm32h757/CM7/Cm7Bringup.c", "-o", f"{alls_obj}/Cm7Bringup.o",
        ) == 0:
            r.ok("CM7 list of start-up stages with the peripheral stages compiles for the H757 platform")
        else:
            r.fail("CM7 list of start-up stages with the peripheral stages does NOT compile for the H757 platform - see errors above")
            failed = True
        gwc_obj = f"{h7}/cm7_gateway_cm7_h757_check_obj"
        self.makedirs(gwc_obj)
        if self.gcc(
            self.cflags_cm7, "-DHYDRA_PLATFORM_H757", "-DHYDRA_GATEWAY_CM7=1", "-DHYDRA_HOST_LINK_MASTER=1", "-DHYDRA_GATEWAY_FDCAN1=1",
            f"-I{root}/src/mcu_stm32h757/CM7", f"-I{root}/src/mcu_stm32h757/CM4/boot", *self.common_inc,
            "-x", "c", "-c", f"{root}/src/mcu_stm32h757/CM7/GatewayCm7.c", "-o", f"{gwc_obj}/GatewayCm7.o",
        ) == 0:
            r.ok("CM7 gateway task (host link, mailbox and stack tier) compiles for the H757 platform")
        else:
            r.fail("CM7 gateway task (host link, mailbox and stack tier) does NOT compile for the H757 platform - see errors above")
            failed = True
        gwf_obj = f"{h7}/cm7_gateway_cm7_field_h757_check_obj"
        self.makedirs(gwf_obj)
        if self.gcc(
            self.cflags_cm7, "-DHYDRA_PLATFORM_H757", "-DHYDRA_GATEWAY_CM7=1", "-DHYDRA_HOST_LINK_MASTER=1", "-DHYDRA_GATEWAY_FDCAN1=1", "-DHYDRA_GATEWAY_FDCAN2=1",
            f"-I{root}/src/mcu_stm32h757/CM7", f"-I{root}/src/mcu_stm32h757/CM4/boot", *self.common_inc,
            "-x", "c", "-c", f"{root}/src/mcu_stm32h757/CM7/GatewayCm7.c", "-o", f"{gwf_obj}/GatewayCm7.o",
        ) == 0:
            r.ok("CM7 gateway task with the field tier (FDCAN2) compiles for the H757 platform")
        else:
            r.fail("CM7 gateway task with the field tier (FDCAN2) does NOT compile for the H757 platform - see errors above")
            failed = True
        urt_obj = f"{h7}/cm7_ui_runtime_task_h757_check_obj"
        self.makedirs(urt_obj)
        if self.gcc(
            self.cflags_cm7, "-DHYDRA_PLATFORM_H757", "-DHYDRA_UI_RUNTIME_CM7=1",
            f"-I{root}/src/mcu_stm32h757/CM7", f"-I{root}/src/mcu_stm32h757/CM4", f"-I{root}/src/ui_h757/core", *self.common_inc,
            "-x", "c", "-c", f"{root}/src/mcu_stm32h757/CM7/UiRuntimeTask.c", "-o", f"{urt_obj}/UiRuntimeTask.o",
        ) == 0:
            r.ok("CM7 task of the interface (runtime, PIN store, stop request and its stack side) compiles for the H757 platform")
        else:
            r.fail("CM7 task of the interface (runtime, PIN store, stop request and its stack side) does NOT compile for the H757 platform - see errors above")
            failed = True
        estop_obj = f"{h7}/cm7_estop_h757_check_obj"
        self.makedirs(estop_obj)
        estop_switches = [
            "-DHYDRA_PLATFORM_H757", "-DHYDRA_ESTOP_CM7=1", "-DHYDRA_CM7_BRINGUP=1", "-DHYDRA_RCC_CM7=1", "-DHYDRA_FDCAN1_START=1", "-DHYDRA_GATEWAY_CM7=1", "-DHYDRA_HOST_LINK_MASTER=1",
            "-DHYDRA_GATEWAY_FDCAN1=1", "-DHYDRA_UI_RUNTIME_CM7=1", "-DHYDRA_ESTOP_LINE_CM7_PORT=GPIOK", "-DHYDRA_ESTOP_LINE_CM7_PIN=GPIO_PIN_0",
            "-DHYDRA_ESTOP_LINE_CM7_CLOCK_ENABLE=__HAL_RCC_GPIOK_CLK_ENABLE()",
        ]
        estop_inc = [f"-I{root}/src/mcu_stm32h757/CM7", f"-I{root}/src/mcu_stm32h757/CM4", f"-I{root}/src/mcu_stm32h757/CM4/boot", f"-I{root}/src/ui_h757/core", *self.common_inc]
        estop_failed = False
        for unit in ("EstopCm7.c", "STM32H757XI_CM7_main.c", "Cm7Bringup.c", "GatewayFdcan1.c", "GatewayCm7.c"):
            flags = self.cflags_cm7_app if unit.endswith("main.c") else self.cflags_cm7
            if self.gcc(flags, *estop_switches, *estop_inc, "-x", "c", "-c", f"{root}/src/mcu_stm32h757/CM7/{unit}", "-o", f"{estop_obj}/{unit[:-2]}.o") != 0:
                estop_failed = True
        if not estop_failed:
            r.ok("CM7 stop emitter, with the main, the stack-bus stage and the gateway that share it, compiles for the H757 platform (src/mcu_stm32h757/CM7/EstopCm7.c)")
        else:
            r.fail("CM7 stop emitter or a unit that shares it does NOT compile for the H757 platform - see errors above")
            failed = True
        fb_obj = f"{h7}/cm7_field_bus_stage_h757_check_obj"
        self.makedirs(fb_obj)
        if self.gcc(
            self.cflags_cm7, "-DHYDRA_PLATFORM_H757", "-DHYDRA_CM7_BRINGUP=1", "-DHYDRA_RCC_CM7=1", "-DHYDRA_FDCAN1_START=1", "-DHYDRA_FDCAN2_START=1",
            f"-I{root}/src/mcu_stm32h757/CM7", *self.common_inc,
            "-x", "c", "-c", f"{root}/src/mcu_stm32h757/CM7/Cm7Bringup.c", "-o", f"{fb_obj}/Cm7Bringup.o",
        ) == 0:
            r.ok("CM7 list of start-up stages with the field-bus stage compiles for the H757 platform")
        else:
            r.fail("CM7 list of start-up stages with the field-bus stage does NOT compile for the H757 platform - see errors above")
            failed = True
        usbh_obj = f"{h7}/cm7_usb_host_fs_h757_check_obj"
        self.makedirs(usbh_obj)
        if self.gcc(
            self.cflags_cm7, "-DHYDRA_PLATFORM_H757", "-DHYDRA_USB_HOST_CM7=1", f"-I{root}/src/mcu_stm32h757/CM7", *self.common_inc,
            "-x", "c", "-c", f"{root}/src/mcu_stm32h757/CM7/UsbHostFs.c", "-o", f"{usbh_obj}/UsbHostFs.o",
        ) == 0:
            r.ok("CM7 USB host (USB_OTG_FS) compiles for the H757 platform")
        else:
            r.fail("CM7 USB host (USB_OTG_FS) does NOT compile for the H757 platform - see errors above")
            failed = True
        adc_obj = f"{h7}/cm7_adc_reader_h757_check_obj"
        self.makedirs(adc_obj)
        if self.gcc(
            self.cflags_cm7, "-DHYDRA_PLATFORM_H757", "-DHYDRA_ADC_CM7=1", f"-I{root}/src/mcu_stm32h757/CM7", *self.common_inc,
            "-x", "c", "-c", f"{root}/src/mcu_stm32h757/CM7/AdcReader.c", "-o", f"{adc_obj}/AdcReader.o",
        ) == 0:
            r.ok("CM7 reader of the ADC compiles for the H757 platform")
        else:
            r.fail("CM7 reader of the ADC does NOT compile for the H757 platform - see errors above")
            failed = True
        dsih_obj = f"{h7}/cm7_dsi_host_h757_check_obj"
        self.makedirs(dsih_obj)
        if self.gcc(
            self.cflags_cm7, "-DHYDRA_PLATFORM_H757", "-DHYDRA_DSI_HOST=1", f"-I{root}/src/mcu_stm32h757/CM7", *self.common_inc,
            "-x", "c", "-c", f"{root}/src/mcu_stm32h757/CM7/DsiHost.c", "-o", f"{dsih_obj}/DsiHost.o",
        ) == 0:
            r.ok("CM7 DSI host compiles for the H757 platform")
        else:
            r.fail("CM7 DSI host does NOT compile for the H757 platform - see errors above")
            failed = True
        if failed:
            self.stop()


class Build:
    def __init__(
        self,
        root: Path | str,
        report: Report,
        runner: Runner = default_runner,
        which: Callable[[str], str | None] = shutil.which,
        env: dict | None = None,
        capture: "Capture | None" = None,
        link: "LinkRunner | None" = None,
    ) -> None:
        self.root = str(root).replace("\\", "/")
        self.report = report
        self.run = runner
        self.capture = capture or default_capture
        self.link = link or default_link
        self.which = which
        self.env = os.environ if env is None else env

    # -- helpers ---------------------------------------------------------------------------------------------------

    def stop(self) -> None:
        self.report.summary()
        raise BuildStopped

    def host_compiler(self) -> str | None:
        wanted = self.env.get("HOST_CC") or "cc"
        if self.which(wanted) is None and self.which("gcc") is None and not os.path.isfile(wanted):
            return None
        return self.env.get("HOST_CC") or self.which("cc") or self.which("gcc")

    # -- stage 1 ---------------------------------------------------------------------------------------------------

    def toolchain(self) -> None:
        r = self.report
        r.step("1. Toolchain")
        if self.which("arm-none-eabi-gcc") is None:
            print("arm-none-eabi-gcc not found - attempting install via apt...")
            if self.which("apt"):
                self.run(["sudo", "apt", "update"], False)
                self.run(
                    [
                        "sudo", "apt", "install", "-y", "gcc-arm-none-eabi", "binutils-arm-none-eabi", "libnewlib-arm-none-eabi",
                        "libstdc++-arm-none-eabi-newlib", "libstdc++-arm-none-eabi-dev", "git",
                    ],
                    False,
                )
            else:
                r.fail("no apt available and arm-none-eabi-gcc is missing - install the ARM GNU Toolchain manually, then re-run this script")
                self.stop()
        if self.which("arm-none-eabi-gcc"):
            r.ok(f"arm-none-eabi-gcc found: {self._first_line(['arm-none-eabi-gcc', '--version'])}")
        else:
            r.fail("arm-none-eabi-gcc still not found after install attempt")
            self.stop()
        for tool in ("arm-none-eabi-objcopy", "arm-none-eabi-size", "arm-none-eabi-nm"):
            if self.which(tool):
                r.ok(f"{tool} found")
            else:
                r.fail(f"{tool} not found - the gcc-arm-none-eabi package should provide this; check your install")
        if self.which("git"):
            r.ok(f"git found: {self._first_line(['git', '--version'])}")
        else:
            r.fail("git not found - needed to fetch ST's own HAL/CMSIS sources.")
            self.stop()
        if self.which("python3"):
            r.ok(f"python3 found: {self._first_line(['python3', '--version'])}")
        else:
            r.fail("python3 not found - required to read the component versions and to run generate_manifest.py.")
            self.stop()

    @staticmethod
    def _first_line(command: list[str]) -> str:
        try:
            text = subprocess.run(command, capture_output=True, text=True, check=False).stdout
        except OSError:
            return ""
        return text.splitlines()[0] if text else ""

    # -- stage 2 ---------------------------------------------------------------------------------------------------

    def compile_stage(self, target: str = "all", finish: bool = False) -> None:
        stage = Stage2(self, target)
        stage.run_all()
        if finish:
            stage.step11()
            stage.summary()

    # -- stage 1b --------------------------------------------------------------------------------------------------

    def host_tests(self) -> None:
        r = self.report
        r.step("1b. Host logic tests (plain gcc, not arm-none-eabi-gcc)")
        if self.env.get("HYDRA_UMC_SKIP_HOST_TESTS", "0") == "1":
            r.warn("host logic tests skipped (HYDRA_UMC_SKIP_HOST_TESTS=1)")
            return
        cc = self.host_compiler()
        if cc is None:
            r.warn("no host C compiler (cc/gcc) found - skipping host logic tests")
            return
        root = self.root
        build = f"{root}/build"
        os.makedirs(build, exist_ok=True)
        tweetnacl_object = f"{build}/host_tests_tweetnacl.o"

        def run_case(case: Case) -> None:
            for compile_ in case.compiles:
                command = compile_.command(root, cc, tweetnacl_object)
                if self.run(command, False) != 0:
                    r.fail(case.fail_compile or f"{case.ok.split(' host ')[0]} host test suite failed to compile")
                    self.stop()
                if case.compiled and compile_ is case.compiles[0] and len(case.compiles) == 1:
                    r.ok(case.compiled)
                if self.run([f"{build}/{compile_.binary}"], compile_.quiet) != 0:
                    if case.rerun_on_failure:
                        self.run([f"{build}/{compile_.binary}"], False)
                    r.fail(case.fail or case.ok.replace(" passed", " FAILED", 1))
                    self.stop()
            r.ok(case.ok)

        cases = host_cases(root)
        # the first case reports its compilation on a line of its own, with the name of the compiler
        first = cases[0]
        command = first.compiles[0].command(root, cc, tweetnacl_object)
        if self.run(command, False) != 0:
            r.fail("host test suite failed to compile")
            self.stop()
        r.ok(f"host test suite compiled ({cc} -std=c11 -Wall -Wextra)")
        if self.run([f"{build}/{first.compiles[0].binary}"], False) != 0:
            r.fail("relay_rx_queue host logic tests FAILED")
            self.stop()
        r.ok(first.ok)
        for case in cases[1:]:
            run_case(case)
        # the vendored TweetNaCl is compiled once, on its own, with its warnings off (third-party text that is not edited for style)
        tweetnacl = [cc, "-std=gnu11", "-w", "-c", f"{root}/{G474_BOOT}/tweetnacl.c", "-o", tweetnacl_object]
        if self.run(tweetnacl, False) != 0:
            r.fail("the vendored TweetNaCl does not compile on the host")
            self.stop()
        for case in bootloader_cases(root):
            run_case(case)
        for message, command in protocol_commands(root, cc):
            if self.run(command, False) != 0:
                r.fail(message.replace("compiles against", "does not compile against"))
                self.stop()
            r.ok(message)
        # static source guards (watchdog window, hand-shifted FDCAN DLC) and the version-bump helper, plain python3 unittest
        if self.which("python3"):
            unittest = ["python3", "-m", "unittest", "discover", "-s", f"{root}/tests", "-p", "test_*.py"]
            if self.run(unittest, True) != 0:
                self.run(unittest, False)
                r.fail("python source-guard and version-bump tests FAILED")
                self.stop()
            r.ok("python source-guard and version-bump tests passed")


def main(argv: Sequence[str] | None = None, runner: Runner = default_runner) -> int:
    parser = argparse.ArgumentParser(description="The firmware build (stage 1: the toolchain check and the logic tests of the host).")
    parser.add_argument("target", nargs="?", default="all")
    parser.add_argument("--clean", action="store_true", help="remove the build folder first")
    parser.add_argument("--host-tests-only", action="store_true", help="run the logic tests of the host and stop")
    parser.add_argument("--compile-only", action="store_true", help="run the compilation and linking of the boards (steps 2 to 10b) and stop")
    parser.add_argument("--root", default=str(Path(__file__).resolve().parent.parent), help="the repository (default: the one this script is in)")
    args = parser.parse_args(argv)
    # what the programs it runs print must come out in the order of the lines of this script, as it does with the shell script
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(line_buffering=True)
    root = Path(args.root)
    report = Report()
    print("Building does not change any version. Raise one explicitly with: python3 bump_firmware_versions.py")
    build = Build(root, report, runner)
    try:
        if args.clean:
            print(f"Removing {root / 'build'} ...")
            shutil.rmtree(root / "build", ignore_errors=True)
        if args.target not in ("all", "g474", "h745"):
            print(f"unknown target {args.target!r}: use all, g474 or h745")
            return 1
        if not args.host_tests_only and not args.compile_only:
            build.toolchain()
        if not args.compile_only:
            build.host_tests()
        if args.host_tests_only:
            report.summary()
            return 0 if report.failed == 0 else 1
        build.compile_stage(args.target, finish=not args.compile_only)
        if args.compile_only:
            report.summary()
        return 0 if report.failed == 0 else 1
    except BuildStopped:
        return 1
    finally:
        if sys.stdin is not None and sys.stdin.isatty():
            try:
                input("\nPress Enter to close this window...")
            except EOFError:
                pass


if __name__ == "__main__":
    sys.exit(main())
