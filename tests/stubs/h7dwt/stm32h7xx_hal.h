/* =============================================================================
 * HYDRA-UMC Firmware - Host test stand-in for the STM32H7 device header (the trace unit and the cycle counter of the core)
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * Just enough of the vendor header for the cycle counter of the CM7 (src/mcu_stm32h757/CM7/PinBenchCm7.c) to compile with the host's plain gcc. The register blocks are plain structures
 * that the test owns.
 */
#ifndef HYDRA_UMC_HOST_STUB_H7_DWT_HAL_H
#define HYDRA_UMC_HOST_STUB_H7_DWT_HAL_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
    volatile uint32_t CTRL, CYCCNT, LAR;
} DWT_Type;

typedef struct {
    volatile uint32_t DEMCR;
} CoreDebug_Type;

extern DWT_Type stub_dwt;
extern CoreDebug_Type stub_coredebug;
#define DWT (&stub_dwt)
#define CoreDebug (&stub_coredebug)
#define CoreDebug_DEMCR_TRCENA_Msk (1UL << 24)
#define DWT_CTRL_CYCCNTENA_Msk (1UL << 0)

#endif /* HYDRA_UMC_HOST_STUB_H7_DWT_HAL_H */
