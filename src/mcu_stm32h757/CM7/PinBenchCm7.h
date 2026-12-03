/* =============================================================================
 * HYDRA-UMC - src/mcu_stm32h757/CM7/PinBenchCm7.h
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * The cycle counter of the core (DWT, CYCCNT) behind the bench that measures what tools/ui_pin_cost.py only estimates: the cycles one PIN check takes on the Cortex-M7
 * (src/ui_h757/core/ui_pin_bench.h runs the PBKDF2 of a fixed PIN and salt and reads the counter before and after). OFF by default: with HYDRA_PIN_BENCH_CM7 0 (as it ships) PinBenchCm7.c
 * compiles to an empty unit and nothing calls it. The number to divide the result by is printed by `py tools/ui_pin_cost.py --bench`; the result replaces `pin_cycles_per_block` (or
 * `pin_hw_cycles_per_block` with HYDRA_PIN_HASH_CM7) of config/ui.cfg. Nothing here has run on a board (bench row 46).
 * ========================================================================== */
#ifndef HYDRA_UMC_PIN_BENCH_CM7_H
#define HYDRA_UMC_PIN_BENCH_CM7_H

#ifndef HYDRA_PIN_BENCH_CM7
#define HYDRA_PIN_BENCH_CM7 0
#endif

#if HYDRA_PIN_BENCH_CM7

#include <stdint.h>

/* Switches the trace unit on, unlocks the counter and starts it from zero. */
void DwtCycles_Enable(void);

/* The counter, in the form ui_cycle_counter_t wants (the context is not used). It wraps at 32 bits. */
uint32_t DwtCycles_Read(void *ctx);

/* Starts the counter and runs the bench for `iterations` (0: the number of config/pin_hash.cfg); the digest of the fixed PIN goes to `out`. Returns the cycles that passed. */
uint32_t PinBenchCm7_Run(uint32_t iterations, uint8_t out[32]);

#endif /* HYDRA_PIN_BENCH_CM7 */

#endif /* HYDRA_UMC_PIN_BENCH_CM7_H */
