/* =============================================================================
 * HYDRA-UMC Firmware - Host test stand-in for the STM32H7 device header (RCC, FLASH and PWR registers)
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * Just enough of the vendor header for the clock set-up of the CM7 (src/mcu_stm32h757/CM7/RccCm7.c) to compile with the host's plain gcc. The register blocks are plain structures
 * that the test owns: it presets the ready flags (or leaves them clear) and reads back what the driver wrote.
 */
#ifndef HYDRA_UMC_HOST_STUB_H7_RCC_HAL_H
#define HYDRA_UMC_HOST_STUB_H7_RCC_HAL_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
    volatile uint32_t CR, CFGR, PLLCKSELR, PLLCFGR, PLL1DIVR, PLL2DIVR, D1CFGR, D2CFGR, D3CFGR, D2CCIP1R;
} RCC_TypeDef;

typedef struct {
    volatile uint32_t ACR;
} FLASH_TypeDef;

typedef struct {
    volatile uint32_t D3CR;
} PWR_TypeDef;

extern RCC_TypeDef stub_rcc;
extern FLASH_TypeDef stub_flash;
extern PWR_TypeDef stub_pwr;
#define RCC (&stub_rcc)
#define FLASH (&stub_flash)
#define PWR (&stub_pwr)

#endif /* HYDRA_UMC_HOST_STUB_H7_RCC_HAL_H */
