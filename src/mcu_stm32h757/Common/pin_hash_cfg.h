/* =============================================================================
 * HYDRA-UMC Firmware - src/mcu_stm32h757/Common/pin_hash_cfg.h
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * pin_hash_cfg.h - the numbers of the hash peripheral behind the PIN check and of its bench (HAL-free, host-testable): the starting values of config/pin_hash.cfg compiled in, and the check
 * the driver makes before it uses them. tools/pin_hash_cfg.py reads the file and the test of the repository keeps the two the same (a build can override a value with -D, which the host
 * tests use to play the other cases). Evidence: simulator.
 * ============================================================================= */
#ifndef HYDRA_UMC_PIN_HASH_CFG_H
#define HYDRA_UMC_PIN_HASH_CFG_H

#include <stdint.h>

#ifndef PHC_SPIN_LIMIT
#define PHC_SPIN_LIMIT 100000U
#endif
#ifndef PHC_BENCH_ITERATIONS
#define PHC_BENCH_ITERATIONS 1000U
#endif

#define PHC_SPIN_LIMIT_MAX 10000000U
#define PHC_BENCH_ITERATIONS_MAX 1000000U

typedef struct {
    uint32_t spin_limit;
    uint32_t bench_iterations;
} PinHashCfg;

static inline void PinHashCfg_Defaults(PinHashCfg *c)
{
    c->spin_limit = PHC_SPIN_LIMIT;
    c->bench_iterations = PHC_BENCH_ITERATIONS;
}

/* 1 when both numbers are inside their ranges */
static inline int PinHashCfg_Valid(const PinHashCfg *c)
{
    if (c == 0) return 0;
    if (c->spin_limit < 1U || c->spin_limit > PHC_SPIN_LIMIT_MAX) return 0;
    if (c->bench_iterations < 1U || c->bench_iterations > PHC_BENCH_ITERATIONS_MAX) return 0;
    return 1;
}

#endif /* HYDRA_UMC_PIN_HASH_CFG_H */
