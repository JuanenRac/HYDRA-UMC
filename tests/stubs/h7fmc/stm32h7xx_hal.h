/* =============================================================================
 * HYDRA-UMC Firmware - Host test stand-in for the STM32H7 device header (FMC registers and the SDRAM windows)
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * Just enough of the vendor header for the SDRAM driver of the CM7 (src/mcu_stm32h757/CM7/SdramFmc.c) to compile with the host's plain gcc. The register blocks are plain structures
 * that the test owns, and the two SDRAM windows are arrays of words (the driver reaches them through the two macros below instead of the addresses of the board).
 */
#ifndef HYDRA_UMC_HOST_STUB_H7_FMC_HAL_H
#define HYDRA_UMC_HOST_STUB_H7_FMC_HAL_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
    volatile uint32_t SDCR[2], SDTR[2], SDCMR, SDRTR, SDSR;
} FMC_Bank5_6_TypeDef;

typedef struct {
    volatile uint32_t BTCR[8];
} FMC_Bank1_TypeDef;

extern FMC_Bank5_6_TypeDef stub_fmc56;
extern FMC_Bank1_TypeDef stub_fmc1;
#define FMC_Bank5_6_R (&stub_fmc56)
#define FMC_Bank1_R (&stub_fmc1)

void stub_clock_enable(int which);
#define __HAL_RCC_FMC_CLK_ENABLE() stub_clock_enable(1)

#define STUB_SDRAM_WORDS 4096u
extern volatile uint32_t stub_sdram1[STUB_SDRAM_WORDS];
extern volatile uint32_t stub_sdram2[STUB_SDRAM_WORDS];
#define SDRAMFMC_BANK1_BASE (stub_sdram1)
#define SDRAMFMC_BANK2_BASE (stub_sdram2)

#endif /* HYDRA_UMC_HOST_STUB_H7_FMC_HAL_H */
