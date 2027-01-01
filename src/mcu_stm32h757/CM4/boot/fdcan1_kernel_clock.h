/* =============================================================================
 * HYDRA-UMC - fdcan1_kernel_clock.h
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * ============================================================================= */
/* The kernel clock of FDCAN1 on the H745 profile, used by the CM4 bootloader and the CM4 application before HAL_FDCAN_Init. The bit timing of that profile assumes
 * HYDRA_STACK_BUS_KERNEL_CLOCK_HZ (16 MHz); the reset selection of FDCANSEL is the HSE, and the H745 bench has no crystal, so PLL2_Q is selected and set to 16 MHz
 * from the HSI64. HYDRA_FDCAN1_KERNEL_CLOCK_EXPLICIT=0 leaves the clock selection as the chip has it. The H757 profile sets its own clock (clock_config.h) and this
 * file does nothing there. The real bit rate on the wire is not measured on a board. */
#ifndef HYDRA_UMC_FDCAN1_KERNEL_CLOCK_H
#define HYDRA_UMC_FDCAN1_KERNEL_CLOCK_H

#include "platform_profile.h"

#ifndef HYDRA_FDCAN1_KERNEL_CLOCK_EXPLICIT
#define HYDRA_FDCAN1_KERNEL_CLOCK_EXPLICIT 1
#endif

#if defined(HYDRA_PLATFORM_H745) && HYDRA_FDCAN1_KERNEL_CLOCK_EXPLICIT
#define HYDRA_FDCAN1_KERNEL_CLOCK_SELECTED 1

#include "stm32h7xx_hal.h"

#define FDCAN1_PLL2_SOURCE_HZ 64000000UL /* HSI64, the reset source of the PLLs and the one the CM4 application uses for PLL1 */
#define FDCAN1_PLL2_M 8U
#define FDCAN1_PLL2_N 40U
#define FDCAN1_PLL2_Q 20U

_Static_assert(FDCAN1_PLL2_SOURCE_HZ / FDCAN1_PLL2_M * FDCAN1_PLL2_N / FDCAN1_PLL2_Q == HYDRA_STACK_BUS_KERNEL_CLOCK_HZ, "PLL2_Q must give the kernel clock of the profile");

static inline HAL_StatusTypeDef Fdcan1Kernel_Select(void)
{
    RCC_PeriphCLKInitTypeDef clock = {0};
    clock.PeriphClockSelection = RCC_PERIPHCLK_FDCAN;
    clock.PLL2.PLL2M = FDCAN1_PLL2_M;
    clock.PLL2.PLL2N = FDCAN1_PLL2_N;
    clock.PLL2.PLL2P = 2U;
    clock.PLL2.PLL2Q = FDCAN1_PLL2_Q;
    clock.PLL2.PLL2R = 2U;
    clock.PLL2.PLL2RGE = RCC_PLL2VCIRANGE_3; /* 8 to 16 MHz reference */
    clock.PLL2.PLL2VCOSEL = RCC_PLL2VCOWIDE;
    clock.PLL2.PLL2FRACN = 0U;
    clock.FdcanClockSelection = RCC_FDCANCLKSOURCE_PLL2;
    return HAL_RCCEx_PeriphCLKConfig(&clock);
}
#else
#define HYDRA_FDCAN1_KERNEL_CLOCK_SELECTED 0
#endif

#endif /* HYDRA_UMC_FDCAN1_KERNEL_CLOCK_H */
