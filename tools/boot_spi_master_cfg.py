# =============================================================================
# HYDRA-UMC - tools/boot_spi_master_cfg.py
# Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
# GPL-3.0-or-later - see LICENSE
# =============================================================================
"""Reader of config/boot_spi_master.cfg, the numbers of the bootloader of the CM7 as SPI master (the C twin is src/mcu_stm32h757/Common/boot_spi_master_cfg.h, which compiles the starting
values in and refuses a set that cannot work; this module refuses the same sets). Evidence: simulator."""
from __future__ import annotations

import configparser
from pathlib import Path

CFG_PATH = Path(__file__).resolve().parents[1] / "config" / "boot_spi_master.cfg"
PORT_COUNT = 11  # GPIOA to GPIOK
POLLS_MAX = 100000
POLL_MS_MAX = 100
ANSWER_WAIT_MAX_MS = 1000
TIMEOUT_MAX_MS = 1000
SPI3_PINS = {(0, 15), (1, 3), (1, 4), (1, 5)}  # PA15 chip select, PB3 SCK, PB4 MISO, PB5 MOSI


def parse_pin(text: str) -> tuple[int, int]:
    """'G10' is port 6, pin 10."""
    text = text.strip().upper()
    if len(text) < 2 or not text[0].isalpha() or not text[1:].isdigit():
        raise ValueError(f"not a pin: {text!r}")
    port, pin = ord(text[0]) - ord("A"), int(text[1:])
    if port >= PORT_COUNT or pin > 15:
        raise ValueError(f"pin outside the chip: {text}")
    return port, pin


def load(path: Path = CFG_PATH) -> dict:
    """The numbers of the file; ready_known is 0 and ready_port/ready_pin are 0 while `ready_pin` is empty."""
    parser = configparser.ConfigParser(inline_comment_prefixes=None)
    parser.read_string(path.read_text(encoding="utf-8"))
    link, spi = parser["link"], parser["spi"]
    ready_text = link.get("ready_pin", "").strip()
    port, pin = parse_pin(ready_text) if ready_text else (0, 0)
    return {
        "ready_timeout_polls": int(link["ready_timeout_polls"]),
        "ready_poll_ms": int(link["ready_poll_ms"]),
        "ready_known": 1 if ready_text else 0,
        "ready_port": port,
        "ready_pin": pin,
        "answer_wait_ms": int(link["answer_wait_ms"]),
        "prescaler": int(spi["prescaler"]),
        "transfer_timeout_ms": int(spi["transfer_timeout_ms"]),
    }


def problems(cfg: dict) -> list[str]:
    """Every reason a set is refused (the checks of BootSpiMasterCfg_Valid)."""
    out = []
    if not 1 <= cfg["ready_timeout_polls"] <= POLLS_MAX:
        out.append("ready_timeout_polls out of range")
    if not 0 <= cfg["ready_poll_ms"] <= POLL_MS_MAX:
        out.append("ready_poll_ms out of range")
    if not 0 <= cfg["answer_wait_ms"] <= ANSWER_WAIT_MAX_MS:
        out.append("answer_wait_ms out of range")
    prescaler = cfg["prescaler"]
    if not 2 <= prescaler <= 256 or prescaler & (prescaler - 1):
        out.append("prescaler is not 2, 4, 8, 16, 32, 64, 128 or 256")
    if not 1 <= cfg["transfer_timeout_ms"] <= TIMEOUT_MAX_MS:
        out.append("transfer_timeout_ms out of range")
    if cfg["ready_known"] not in (0, 1):
        out.append("ready_known is 0 or 1")
    elif cfg["ready_known"]:
        if cfg["ready_port"] >= PORT_COUNT or cfg["ready_pin"] > 15:
            out.append("the READY pin is outside the chip")
        elif (cfg["ready_port"], cfg["ready_pin"]) in SPI3_PINS:
            out.append("the READY pin is a pin of SPI3")
    return out
