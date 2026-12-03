# =============================================================================
# HYDRA-UMC - tools/sdram_pins.py
# Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
# GPL-3.0-or-later - see LICENSE
# =============================================================================
"""Reader of config/sdram_pins.cfg, the pins of the FMC towards the SDRAM of the H757 board, and the plan of which pins of each port are given the alternate function of the FMC (the C twin
is src/mcu_stm32h757/Common/fmc_pins.h, which compiles the starting values in and refuses a table with a pin named twice or a port outside the chip). The values are those of the
alternate-function map of the chip and of the CubeMX project of the board, not yet read from the netlist. Evidence: simulator."""
from __future__ import annotations

import configparser
from pathlib import Path

CFG_PATH = Path(__file__).resolve().parents[1] / "config" / "sdram_pins.cfg"
PORT_COUNT = 11  # GPIOA to GPIOK


def parse_pin(text: str) -> tuple[int, int]:
    """'PD14' is port 3, pin 14."""
    text = text.strip().upper()
    if len(text) < 3 or text[0] != "P" or not text[1].isalpha() or not text[2:].isdigit():
        raise ValueError(f"not a pin: {text!r}")
    port, pin = ord(text[1]) - ord("A"), int(text[2:])
    if port >= PORT_COUNT or pin > 15:
        raise ValueError(f"pin outside the chip: {text}")
    return port, pin


def pin_list(text: str) -> list[tuple[int, int]]:
    return [parse_pin(item) for item in text.split(",") if item.strip()]


def load(path: Path = CFG_PATH) -> dict:
    """The groups of pins of the file, each as a list of (port, pin) in the order of the signals."""
    parser = configparser.ConfigParser(inline_comment_prefixes=None)
    parser.read_string(path.read_text(encoding="utf-8"))
    bus, control = parser["bus"], parser["control"]
    return {
        "alternate": int(bus["alternate"]),
        "data": pin_list(bus["data"]),
        "address": pin_list(bus["address"]),
        "bank_address": pin_list(bus["bank_address"]),
        "byte_lanes": pin_list(bus["byte_lanes"]),
        "control": [parse_pin(control[name]) for name in ("sdclk", "sdncas", "sdnras", "sdnwe")],
        "bank1": [parse_pin(parser["bank1"][name]) for name in ("cs", "cke")],
        "bank2": [parse_pin(parser["bank2"][name]) for name in ("cs", "cke")],
    }


def problems(pins: dict) -> list[str]:
    """Every reason a set is refused (the checks of FmcPins_Valid and the sizes of the groups)."""
    out = []
    sizes = {"data": 32, "address": 13, "bank_address": 2, "byte_lanes": 4, "control": 4, "bank1": 2, "bank2": 2}
    for name, size in sizes.items():
        if len(pins[name]) != size:
            out.append(f"{name} has {len(pins[name])} pins, not {size}")
    if not 0 <= pins["alternate"] <= 15:
        out.append("alternate function above 15")
    every = [pin for name in sizes for pin in pins[name]]
    if len(set(every)) != len(every):
        out.append("a pin is named twice")
    return out


def plan(pins: dict, data_bits: int, bank1: bool, bank2: bool) -> list[tuple[int, int]]:
    """(port, mask) of the ports that have pins to set up, in the order of the ports (the plan of FmcPins_Plan)."""
    if data_bits not in (16, 32):
        return []
    chosen = pins["data"][:data_bits] + pins["address"] + pins["bank_address"] + pins["byte_lanes"][: data_bits // 8] + pins["control"]
    if bank1:
        chosen += pins["bank1"]
    if bank2:
        chosen += pins["bank2"]
    masks: dict[int, int] = {}
    for port, pin in chosen:
        masks[port] = masks.get(port, 0) | (1 << pin)
    return sorted(masks.items())
