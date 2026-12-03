#!/usr/bin/env python3
# =============================================================================
# HYDRA-UMC - tools/gen_platform_header.py
# Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
# GPL-3.0-or-later - see LICENSE
# =============================================================================
"""Writes src/mcu_stm32h757/Common/platform_profile.h from docs/platform_profiles.json, so the firmware reads the numbers of a platform from one place.

    python tools/gen_platform_header.py           write the header
    python tools/gen_platform_header.py --check   exit 1 when the header is not what the profiles say

The header holds, for each profile, the SPI role of the link to the host, the owner of each peripheral, the bit timing of the stack bus and the regions of the memory map,
and selects one profile with `HYDRA_PLATFORM` (`HYDRA_PLATFORM_H757`, the board of production, is the default; `HYDRA_PLATFORM_H745` or `-DHYDRA_DEFAULT_PLATFORM_H757=0` selects the explicit profile of the earlier bench board,
and a platform named on the command line always wins). `HYDRA_SPI_ROLE` may be set on the command line (`HYDRA_SPI_ROLE_MASTER` or `HYDRA_SPI_ROLE_SLAVE`) and otherwise follows the profile: master on the H757,
slave on the H745 (the CM5 path). The stack-bus timing of the CM4 sources is read from it. Evidence: simulator (the header is checked against the profiles)."""
from __future__ import annotations

import argparse
import sys
from pathlib import Path

import platform_profile as pp

ROOT = Path(__file__).resolve().parents[1]
HEADER_PATH = ROOT / "src" / "mcu_stm32h757" / "Common" / "platform_profile.h"
OWNER_CODE = {"CM4": 4, "CM7": 7}
SPI45SEL_CODE = {"apb2": 0, "pll2_q": 1, "pll3_q": 2}  # the field SPI45SEL of D2CCIP1R (tools/rcc_plan.py holds the same table)


def _macro(name: str) -> str:
    return name.upper().replace("-", "_")


def render(document: dict | None = None) -> str:
    document = document or pp.load()
    out: list[str] = []
    w = out.append
    w("/* =============================================================================")
    w(" * HYDRA-UMC - platform_profile.h")
    w(" * GENERATED from docs/platform_profiles.json by tools/gen_platform_header.py - do not edit by hand.")
    w(" * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>")
    w(" * GPL-3.0-or-later - see LICENSE")
    w(" * ============================================================================= */")
    w("#ifndef HYDRA_PLATFORM_PROFILE_H")
    w("#define HYDRA_PLATFORM_PROFILE_H")
    w("")
    w("#define HYDRA_SPI_ROLE_SLAVE 0")
    w("#define HYDRA_SPI_ROLE_MASTER 1")
    w("#define HYDRA_OWNER_CM4 4")
    w("#define HYDRA_OWNER_CM7 7")
    w("")
    w("#if !defined(HYDRA_PLATFORM_H745) && !defined(HYDRA_PLATFORM_H757)")
    w("#ifndef HYDRA_DEFAULT_PLATFORM_H757")
    w("#define HYDRA_DEFAULT_PLATFORM_H757 1 /* the board of production is the default; -DHYDRA_DEFAULT_PLATFORM_H757=0 builds the H745 of the earlier bench */")
    w("#endif")
    w("#if HYDRA_DEFAULT_PLATFORM_H757")
    w("#define HYDRA_PLATFORM_H757 1")
    w("#else")
    w("#define HYDRA_PLATFORM_H745 1 /* the explicit profile of the earlier bench board */")
    w("#endif")
    w("#endif")
    w("#if defined(HYDRA_PLATFORM_H745) && defined(HYDRA_PLATFORM_H757)")
    w("#error \"choose one platform: HYDRA_PLATFORM_H745 or HYDRA_PLATFORM_H757\"")
    w("#endif")
    w("")
    first = True
    for macro, name in (("HYDRA_PLATFORM_H745", "h745_current"), ("HYDRA_PLATFORM_H757", "h757_target")):
        profile = document["profiles"][name]
        w(("#if defined(%s)" if first else "#elif defined(%s)") % macro)
        first = False
        w(f"/* {profile['device']} - {profile['status']} */")
        role = "HYDRA_SPI_ROLE_MASTER" if profile["host"]["spi_role"] == "master" else "HYDRA_SPI_ROLE_SLAVE"
        w("#ifndef HYDRA_SPI_ROLE")
        w(f"#define HYDRA_SPI_ROLE {role} /* default of this platform: the host is {profile['host']['module']} */")
        w("#endif")
        for peripheral, owner in profile["peripheral_owner"].items():
            w(f"#define HYDRA_OWNER_{_macro(peripheral)} HYDRA_OWNER_{owner}")
            if peripheral.startswith("SPI"):
                # the SPI of the host link has another number on each board (SPI1 on the earlier bench board, SPI3 on the H757 board): the sources use these two names
                w(f"#define HYDRA_OWNER_HOST_SPI HYDRA_OWNER_{owner}")
                w(f"#define HYDRA_HOST_SPI_INSTANCE {int(peripheral[3:])}")
        host_spi = profile.get("host_spi")
        if host_spi:
            w(f"#define HYDRA_HOST_SPI_PRESCALER {host_spi['prescaler']}U")
            w(f"#define HYDRA_HOST_SPI_CLOCK_HZ {host_spi['clock_hz']}UL")
        bus = profile["stack_bus"]
        w(f"#define HYDRA_STACK_BUS_KERNEL_CLOCK_HZ {bus['kernel_clock_hz']}UL")
        w(f"#define HYDRA_STACK_BUS_PRESCALER {bus['prescaler']}U")
        w(f"#define HYDRA_STACK_BUS_SYNC_JUMP_WIDTH {bus['sync_jump_width']}U")
        w(f"#define HYDRA_STACK_BUS_TIME_SEG1 {bus['time_segment_1']}U")
        w(f"#define HYDRA_STACK_BUS_TIME_SEG2 {bus['time_segment_2']}U")
        w(f"#define HYDRA_STACK_BUS_BIT_RATE_BPS {int(pp.bit_rate(bus))}UL")
        if "pll" in profile:
            w(f"#define HYDRA_CLOCK_HSE_HZ {profile['hse_hz']}UL")
            for pll_name, pll in profile["pll"].items():
                number = pll_name[-1]
                w(f"#define HYDRA_CLOCK_PLL{number}_DIVM {pll['divm']}U")
                w(f"#define HYDRA_CLOCK_PLL{number}_DIVN {pll['divn']}U")
                for output, divider in pp.PLL_DIVIDERS[pll_name].items():
                    w(f"#define HYDRA_CLOCK_{output.upper()}_DIV {divider}U")
            if "rcc_poll_limit" in profile:
                w(f"#define HYDRA_CLOCK_POLL_LIMIT {profile['rcc_poll_limit']}UL /* polls of a ready flag before the clock set-up gives up */")
            for output, hz in profile["clocks_hz"].items():
                w(f"#define HYDRA_CLOCK_{output.upper()}_HZ {hz}UL")
            for peripheral, source in profile.get("kernel_select", {}).items():
                w(f"#define HYDRA_CLOCK_{peripheral.upper()}_SEL {SPI45SEL_CODE[source]}UL /* the source of the kernel clock of {peripheral.upper()}: {source} */")
        nor = profile.get("new_peripherals", {}).get("SPI5_NOR_FLASH")
        if nor and "capacity_bytes" in nor:
            w(f"#define HYDRA_NOR_CAPACITY_BYTES {nor['capacity_bytes']}UL")
            w(f"#define HYDRA_NOR_PAGE_BYTES {nor['page_bytes']}U")
            w(f"#define HYDRA_NOR_SECTOR_BYTES {nor['sector_bytes']}U")
            w(f"#define HYDRA_NOR_JEDEC_ID 0x{nor['jedec_id']}UL")
            w(f"#define HYDRA_NOR_BUSY_POLL_LIMIT {nor['busy_poll_limit']}UL")
            w(f"#define HYDRA_NOR_SPI_CLOCK_HZ {nor['clock_hz']}UL")
        sdram = profile.get("new_peripherals", {}).get("FMC", {}).get("sdram")
        if sdram:
            w(f"#define HYDRA_SDRAM_BUS_WIDTH_BITS {sdram['bus_width_bits']}U")
            w(f"#define HYDRA_SDRAM_INTERNAL_BANKS {sdram['internal_banks']}U")
            w(f"#define HYDRA_SDRAM_ROW_BITS {sdram['row_bits']}U")
            w(f"#define HYDRA_SDRAM_COLUMN_BITS {sdram['column_bits']}U")
            w(f"#define HYDRA_SDRAM_CAS_LATENCY {sdram['cas_latency']}U")
            w(f"#define HYDRA_SDRAM_SDCLK_PERIOD_HCLK {sdram['sdclk_period_hclk']}U")
            w(f"#define HYDRA_SDRAM_READ_BURST {int(sdram['read_burst'])}U")
            w(f"#define HYDRA_SDRAM_READ_PIPE_DELAY_HCLK {sdram['read_pipe_delay_hclk']}U")
            w(f"#define HYDRA_SDRAM_REFRESH_PERIOD_MS {sdram['refresh_period_ms']}U")
            w(f"#define HYDRA_SDRAM_REFRESH_MARGIN_CYCLES {sdram['refresh_margin_cycles']}U")
            w(f"#define HYDRA_SDRAM_STARTUP_DELAY_US {sdram['startup_delay_us']}U")
            w(f"#define HYDRA_SDRAM_AUTO_REFRESH_CYCLES {sdram['auto_refresh_cycles']}U")
            for timing, cycles in sdram["timing_sdclk_cycles"].items():
                w(f"#define HYDRA_SDRAM_{timing.upper()} {cycles}U")
            for bank in sdram["banks"]:
                n = bank["fmc_bank"]
                w(f"#ifndef HYDRA_SDRAM_BANK{n}_ENABLED")
                w(f"#define HYDRA_SDRAM_BANK{n}_ENABLED {int(bank['enabled'])} /* a bank that is not enabled is not initialised */")
                w("#endif")
                w(f"#define HYDRA_SDRAM_BANK{n}_SIZE_BYTES {bank['size_bytes']}UL /* the window the firmware uses, at most what the geometry holds */")
        for region in profile["memory_map"]["regions"]:
            base = f"HYDRA_MEM_{_macro(region['name'])}"
            w(f"#define {base}_ORIGIN 0x{region['origin']:08X}UL")
            w(f"#define {base}_LENGTH 0x{region['length']:08X}UL")
    w("#endif")
    w("")
    w("#if HYDRA_SPI_ROLE != HYDRA_SPI_ROLE_SLAVE && HYDRA_SPI_ROLE != HYDRA_SPI_ROLE_MASTER")
    w("#error \"HYDRA_SPI_ROLE must be HYDRA_SPI_ROLE_MASTER or HYDRA_SPI_ROLE_SLAVE\"")
    w("#endif")
    w("")
    w("#endif /* HYDRA_PLATFORM_PROFILE_H */")
    return "\n".join(out) + "\n"


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.split("\n", 1)[0])
    parser.add_argument("--check", action="store_true")
    args = parser.parse_args(argv)
    text = render()
    if args.check:
        current = HEADER_PATH.read_bytes().decode("utf-8").replace("\r\n", "\n") if HEADER_PATH.is_file() else ""
        if current != text:
            print("PLATFORM_HEADER=FAIL platform_profile.h is not what docs/platform_profiles.json says: run tools/gen_platform_header.py", file=sys.stderr)
            return 1
        print("PLATFORM_HEADER=PASS")
        return 0
    HEADER_PATH.write_bytes(text.encode("utf-8"))
    print(f"wrote {HEADER_PATH}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
