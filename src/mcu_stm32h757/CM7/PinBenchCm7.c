/* =============================================================================
 * HYDRA-UMC - src/mcu_stm32h757/CM7/PinBenchCm7.c
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * The DWT cycle counter and the call of the PIN bench; see PinBenchCm7.h. The counter of the Cortex-M7 has to be unlocked (the lock access register) before it can be enabled.
 * ========================================================================== */
#include "PinBenchCm7.h"

#if HYDRA_PIN_BENCH_CM7

#include "stm32h7xx_hal.h"
#include "pin_hash_cfg.h"
#include "ui_pin_bench.h"

#define PINBENCH_DWT_UNLOCK 0xC5ACCE55UL

void DwtCycles_Enable(void)
{
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->LAR = PINBENCH_DWT_UNLOCK;
    DWT->CYCCNT = 0;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
}

uint32_t DwtCycles_Read(void *ctx)
{
    (void)ctx;
    return DWT->CYCCNT;
}

uint32_t PinBenchCm7_Run(uint32_t iterations, uint8_t out[32])
{
    PinHashCfg cfg;
    PinHashCfg_Defaults(&cfg);
    const ui_cycle_counter_t counter = {DwtCycles_Read, 0};
    DwtCycles_Enable();
    return ui_pin_bench(&counter, iterations != 0U ? iterations : cfg.bench_iterations, out);
}

#endif /* HYDRA_PIN_BENCH_CM7 */
