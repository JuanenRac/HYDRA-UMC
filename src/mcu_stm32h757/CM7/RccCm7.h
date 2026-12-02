/* =============================================================================
 * HYDRA-UMC - src/mcu_stm32h757/CM7/RccCm7.h
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * The registers behind the clock set-up of the CM7 of the H757 board. Common/clock_config.h runs the sequence (flash latency, crystal, both PLLs, the bus dividers, the FDCAN and
 * SPI5 kernel clocks, the switch of the core clock to PLL1) through the callbacks of RccOps; this unit gives those callbacks the real registers (RCC, FLASH->ACR) and raises the
 * voltage scale first, because the core clock of 400 MHz needs scale 1. OFF by default: with HYDRA_RCC_CM7 0 (as it ships) RccCm7.c compiles to an empty unit and nothing in
 * main of the CM7 calls it. The layout of the registers is that of the STM32H7 family and is still to be confirmed with the reference manual; nothing here has run on a board
 * (bench row 42 measures SYSCLK, the FDCAN kernel clock and the flash wait states).
 * ========================================================================== */
#ifndef HYDRA_UMC_RCC_CM7_H
#define HYDRA_UMC_RCC_CM7_H

#ifndef HYDRA_RCC_CM7
#define HYDRA_RCC_CM7 0
#endif

#if HYDRA_RCC_CM7

#include <stdint.h>

#include "stm32h7xx_hal.h"
#include "clock_config.h"

/* RccCm7_Run returns 0 (RCC_OK), 1 to 3 (the RccStatus of Rcc_Configure: crystal, PLL, switch) or this one when the voltage scale did not become ready (no register of the
 * clock tree is touched then). */
#define RCCM7_E_VOLTAGE 4

/* The callbacks of the real registers; the context is not used. */
const RccOps *RccCm7_Ops(void);

/* Raises the voltage scale, then runs Rcc_Configure on the real registers. The core clock is switched only when everything before it became ready. */
int RccCm7_Run(void);

#endif /* HYDRA_RCC_CM7 */

#endif /* HYDRA_UMC_RCC_CM7_H */
