/* =============================================================================
 * HYDRA-UMC Firmware - src/mcu_stm32h757/Common/boot_tick.h
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * boot_tick.h - the millisecond counter of the start-up of the CM7 (HAL-free, host-testable). The bootloader jumps to the application with interrupts disabled and the tick of the
 * scheduler does not exist before it runs, so a counter that needs an interrupt stands still and no HAL time-out of the start-up list can expire. This one is read from the cycle counter
 * of the core (DWT->CYCCNT) and needs no interrupt. The counter is 32 bits wide (it wraps every 8.9 s at 480 MHz): it has to be read more often than that, which every HAL wait does.
 * The core clock is given at each call, so the change of the clock tree during the start-up is followed. tests/test_boot_tick.c. Evidence: simulator; not run on a board.
 * ============================================================================= */
#ifndef HYDRA_UMC_BOOT_TICK_H
#define HYDRA_UMC_BOOT_TICK_H

#include <stdint.h>

typedef struct {
    uint32_t last_cycles; /* the cycle counter at the last read */
    uint32_t rest;        /* cycles that have not made a millisecond yet */
    uint32_t ms;
} BootTick;

static inline void BootTick_Start(BootTick *t, uint32_t cycles)
{
    t->last_cycles = cycles;
    t->rest = 0U;
    t->ms = 0U;
}

/* The milliseconds since BootTick_Start. A core clock under 1 kHz leaves the count as it is. */
static inline uint32_t BootTick_Now(BootTick *t, uint32_t cycles, uint32_t core_hz)
{
    const uint32_t per_ms = core_hz / 1000U;
    uint32_t delta;
    if (per_ms == 0U) return t->ms;
    delta = cycles - t->last_cycles;
    t->last_cycles = cycles;
    t->ms += delta / per_ms;
    t->rest += delta % per_ms;
    t->ms += t->rest / per_ms;
    t->rest %= per_ms;
    return t->ms;
}

#endif /* HYDRA_UMC_BOOT_TICK_H */
