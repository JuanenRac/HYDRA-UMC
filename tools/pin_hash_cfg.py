# =============================================================================
# HYDRA-UMC - tools/pin_hash_cfg.py
# Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
# GPL-3.0-or-later - see LICENSE
# =============================================================================
"""Reader of config/pin_hash.cfg, the numbers of the hash peripheral behind the PIN check and of its bench (the C twin is src/mcu_stm32h757/Common/pin_hash_cfg.h, which compiles the starting
values in and refuses a set outside its ranges; this module refuses the same sets). Evidence: simulator."""
from __future__ import annotations

import configparser
from pathlib import Path

CFG_PATH = Path(__file__).resolve().parents[1] / "config" / "pin_hash.cfg"
SPIN_LIMIT_MAX = 10000000
BENCH_ITERATIONS_MAX = 1000000


def load(path: Path = CFG_PATH) -> dict:
    parser = configparser.ConfigParser(inline_comment_prefixes=None)
    parser.read_string(path.read_text(encoding="utf-8"))
    return {"spin_limit": int(parser["hash"]["spin_limit"]), "bench_iterations": int(parser["bench"]["iterations"])}


def problems(cfg: dict) -> list[str]:
    """Every reason a set is refused (the checks of PinHashCfg_Valid)."""
    out = []
    if not 1 <= cfg["spin_limit"] <= SPIN_LIMIT_MAX:
        out.append("spin_limit out of range")
    if not 1 <= cfg["bench_iterations"] <= BENCH_ITERATIONS_MAX:
        out.append("bench iterations out of range")
    return out
