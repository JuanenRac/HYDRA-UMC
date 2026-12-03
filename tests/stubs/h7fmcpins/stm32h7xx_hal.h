/* =============================================================================
 * HYDRA-UMC Firmware - Host test stand-in for the STM32H7 device header (FMC registers, the SDRAM windows and the pins of the FMC)
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * Just enough of the vendor header for the SDRAM driver of the CM7 (src/mcu_stm32h757/CM7/SdramFmc.c) to compile with the host's plain gcc. The register blocks are plain structures
 * that the test owns, and the two SDRAM windows are arrays of words (the driver reaches them through the two macros below instead of the addresses of the board).
 */
#ifndef HYDRA_UMC_HOST_STUB_H7_FMCPINS_HAL_H
#define HYDRA_UMC_HOST_STUB_H7_FMCPINS_HAL_H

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

typedef struct { int port_id; } GPIO_TypeDef;
typedef struct { volatile uint32_t AHB4ENR; } RCC_TypeDef;
typedef struct { uint32_t Pin, Mode, Pull, Speed, Alternate; } GPIO_InitTypeDef;

extern GPIO_TypeDef stub_gpioa;
extern RCC_TypeDef stub_rcc;
#define GPIOA_BASE 0x58020000UL /* only the distance between two ports is used (CM7/SdramFmc.c) */
#define GPIOB_BASE 0x58020400UL
#define RCC (&stub_rcc)

#define GPIO_MODE_AF_PP 2u
#define GPIO_NOPULL 0u
#define GPIO_SPEED_FREQ_VERY_HIGH 3u

void HAL_GPIO_Init(GPIO_TypeDef *port, GPIO_InitTypeDef *init);

void stub_clock_enable(int which);
#define __HAL_RCC_FMC_CLK_ENABLE() stub_clock_enable(1)

#define STUB_SDRAM_WORDS 4096u
extern volatile uint32_t stub_sdram1[STUB_SDRAM_WORDS];
extern volatile uint32_t stub_sdram2[STUB_SDRAM_WORDS];
#define SDRAMFMC_BANK1_BASE (stub_sdram1)
#define SDRAMFMC_BANK2_BASE (stub_sdram2)

#endif /* HYDRA_UMC_HOST_STUB_H7_FMCPINS_HAL_H */
