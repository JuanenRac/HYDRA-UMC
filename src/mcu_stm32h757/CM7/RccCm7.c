/* =============================================================================
 * HYDRA-UMC - src/mcu_stm32h757/CM7/RccCm7.c
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * The real registers of the clock set-up of the CM7; see RccCm7.h and Common/clock_config.h. A write of the plan goes to the register it names, except for the two registers
 * that hold fields of other clocks: the core clock switch (CFGR, field SW, bits 2:0) and the kernel clock selectors (D2CCIP1R, fields FDCANSEL 29:28 and SPI45SEL 18:16) are changed
 * field by field, so the status field SWS and the selectors of the other peripherals keep what they had.
 * ========================================================================== */
#include <stddef.h>

#include "RccCm7.h"

#if HYDRA_RCC_CM7

#if !defined(HYDRA_PLATFORM_H757)
#error "the clock set-up of the CM7 is for the H757 platform: build with -DHYDRA_PLATFORM_H757"
#endif

#define RCCM7_CFGR_SW_MASK 7UL
#define RCCM7_D2CCIP1R_FIELDS ((3UL << 28) | (7UL << 16))
#define RCCM7_FLASH_ACR_FIELDS (0xFUL | (3UL << 4)) /* LATENCY (3:0) and WRHIGHFREQ (5:4) */
#define RCCM7_PWR_D3CR_VOS_MASK (3UL << 14)
#define RCCM7_PWR_D3CR_VOS1 (3UL << 14)
#define RCCM7_PWR_D3CR_VOSRDY (1UL << 13)

/* the wait states and the programming delay the flash needs for a bus clock at the voltage scale 1 (the same number goes to both fields) */
static uint32_t RccCm7_WaitStates(uint32_t hclk_hz)
{
    if (hclk_hz <= 70000000UL) return 0UL;
    if (hclk_hz <= 140000000UL) return 1UL;
    if (hclk_hz <= 210000000UL) return 2UL;
    return 3UL;
}

static void RccCm7_FlashLatency(void *ctx, uint32_t hclk_hz)
{
    (void)ctx;
    uint32_t ws = RccCm7_WaitStates(hclk_hz);
    FLASH->ACR = (FLASH->ACR & ~RCCM7_FLASH_ACR_FIELDS) | ws | (ws << 4);
}

static volatile uint32_t *RccCm7_Reg(RccReg reg)
{
    switch (reg) {
    case RCC_REG_CR: return &RCC->CR;
    case RCC_REG_PLLCKSELR: return &RCC->PLLCKSELR;
    case RCC_REG_PLLCFGR: return &RCC->PLLCFGR;
    case RCC_REG_PLL1DIVR: return &RCC->PLL1DIVR;
    case RCC_REG_PLL2DIVR: return &RCC->PLL2DIVR;
    case RCC_REG_D1CFGR: return &RCC->D1CFGR;
    case RCC_REG_D2CFGR: return &RCC->D2CFGR;
    case RCC_REG_D3CFGR: return &RCC->D3CFGR;
    case RCC_REG_D2CCIP1R: return &RCC->D2CCIP1R;
    default: return &RCC->CFGR;
    }
}

static void RccCm7_Write(void *ctx, RccReg reg, uint32_t value)
{
    (void)ctx;
    volatile uint32_t *r = RccCm7_Reg(reg);
    if (reg == RCC_REG_CFGR) {
        *r = (*r & ~RCCM7_CFGR_SW_MASK) | (value & RCCM7_CFGR_SW_MASK);
    } else if (reg == RCC_REG_D2CCIP1R) {
        *r = (*r & ~RCCM7_D2CCIP1R_FIELDS) | (value & RCCM7_D2CCIP1R_FIELDS);
    } else {
        *r = value;
    }
}

static void RccCm7_SetBits(void *ctx, RccReg reg, uint32_t mask)
{
    (void)ctx;
    volatile uint32_t *r = RccCm7_Reg(reg);
    *r = *r | mask;
}

static uint32_t RccCm7_Read(void *ctx, RccReg reg)
{
    (void)ctx;
    return *RccCm7_Reg(reg);
}

const RccOps *RccCm7_Ops(void)
{
    static const RccOps ops = {RccCm7_FlashLatency, RccCm7_Write, RccCm7_SetBits, RccCm7_Read};
    return &ops;
}

int RccCm7_Run(void)
{
    PWR->D3CR = (PWR->D3CR & ~RCCM7_PWR_D3CR_VOS_MASK) | RCCM7_PWR_D3CR_VOS1;
    unsigned long poll = 0;
    while ((PWR->D3CR & RCCM7_PWR_D3CR_VOSRDY) == 0UL) {
        if (++poll >= HYDRA_CLOCK_POLL_LIMIT) return RCCM7_E_VOLTAGE;
    }
    return (int)Rcc_Configure(RccCm7_Ops(), NULL);
}

#endif /* HYDRA_RCC_CM7 */
