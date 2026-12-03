/* =============================================================================
 * HYDRA-UMC - src/mcu_stm32h757/CM7/SdramFmc.c
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * The real FMC registers of the SDRAM start-up and the volatile windows of the memory test; see SdramFmc.h, Common/sdram_init.h and Common/memtest.h.
 * ========================================================================== */
#include "SdramFmc.h"

#if HYDRA_SDRAM_FMC

#define SDRAMFMC_FMCEN (1UL << 31)    /* FMCEN of BCR1: the controller of the memories is enabled */
#define SDRAMFMC_SDSR_BUSY (1UL << 5) /* BUSY of SDSR: a command is still being carried out */
#define SDRAMFMC_BUSY_POLL_LIMIT 200000UL

#if HYDRA_SDRAM_FMC_PINS
#include "fmc_pins.h"

/* GPIOA..GPIOK sit at the same distance from each other on this chip. */
static GPIO_TypeDef *SdramFmc_PortOf(uint8_t index)
{
    return (GPIO_TypeDef *)(GPIOA_BASE + (uint32_t)index * (GPIOB_BASE - GPIOA_BASE));
}

int SdramFmc_SetupPins(void)
{
    FmcPortMask plan[FMCP_PORT_COUNT];
    if (!FmcPins_Valid()) return 0;
    const uint32_t ports = FmcPins_Plan(HYDRA_SDRAM_BUS_WIDTH_BITS, HYDRA_SDRAM_BANK1_ENABLED, HYDRA_SDRAM_BANK2_ENABLED, plan);
    if (ports == 0U) return 0;
    for (uint32_t i = 0; i < ports; i++) {
        RCC->AHB4ENR |= (1UL << plan[i].port); /* bit n of AHB4ENR is the clock of GPIOn */
        (void)RCC->AHB4ENR;                    /* the enable has taken effect before the first access */
        GPIO_InitTypeDef init = {0};
        init.Pin = plan[i].mask;
        init.Mode = GPIO_MODE_AF_PP;
        init.Pull = GPIO_NOPULL;
        init.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
        init.Alternate = FMCP_ALTERNATE;
        HAL_GPIO_Init(SdramFmc_PortOf(plan[i].port), &init);
    }
    return 1;
}
#endif

static void SdramFmc_WriteReg(void *ctx, SdramReg reg, uint32_t value)
{
    (void)ctx;
    switch (reg) {
    case SDRAM_REG_SDCR1: FMC_Bank5_6_R->SDCR[0] = value; break;
    case SDRAM_REG_SDTR1: FMC_Bank5_6_R->SDTR[0] = value; break;
    case SDRAM_REG_SDCR2: FMC_Bank5_6_R->SDCR[1] = value; break;
    case SDRAM_REG_SDTR2: FMC_Bank5_6_R->SDTR[1] = value; break;
    case SDRAM_REG_SDCMR: FMC_Bank5_6_R->SDCMR = value; break;
    default: FMC_Bank5_6_R->SDRTR = value; break;
    }
}

static int SdramFmc_WaitNotBusy(void *ctx)
{
    (void)ctx;
    for (unsigned long poll = 0; poll < SDRAMFMC_BUSY_POLL_LIMIT; poll++) {
        if ((FMC_Bank5_6_R->SDSR & SDRAMFMC_SDSR_BUSY) == 0UL) return 1;
    }
    return 0;
}

/* A busy loop of at least `microseconds`: a pass takes at least one core cycle, so the number of passes is the number of cycles of the wait. */
static void SdramFmc_WaitUs(void *ctx, uint32_t microseconds)
{
    (void)ctx;
    volatile uint32_t passes = microseconds * (uint32_t)(HYDRA_CLOCK_SYSCLK_HZ / 1000000UL);
    while (passes != 0u) passes = passes - 1u;
}

static uint32_t SdramFmc_Read(void *ctx, uint32_t word_index)
{
    return ((volatile uint32_t *)ctx)[word_index];
}

static void SdramFmc_Write(void *ctx, uint32_t word_index, uint32_t value)
{
    ((volatile uint32_t *)ctx)[word_index] = value;
}

int SdramFmc_Start(void)
{
    static const SdramOps ops = {SdramFmc_WriteReg, SdramFmc_WaitNotBusy, SdramFmc_WaitUs};
#if HYDRA_SDRAM_FMC_PINS
    if (!SdramFmc_SetupPins()) return SDRAMFMC_E_PINS;
#endif
    __HAL_RCC_FMC_CLK_ENABLE();
    FMC_Bank1_R->BTCR[0] = FMC_Bank1_R->BTCR[0] | SDRAMFMC_FMCEN;
    return (int)Sdram_Start(&ops, NULL);
}

MemtestStatus SdramFmc_Test(unsigned bank, uint32_t words, MemtestReport *report)
{
    static const MemOps ops = {SdramFmc_Read, SdramFmc_Write};
    if (report == NULL) return MEMTEST_BAD_WINDOW;
    volatile uint32_t *base = NULL;
    uint64_t size = 0u;
    if (bank == 1u && HYDRA_SDRAM_BANK1_ENABLED) {
        base = SDRAMFMC_BANK1_BASE;
        size = HYDRA_SDRAM_BANK1_SIZE_BYTES;
    } else if (bank == 2u && HYDRA_SDRAM_BANK2_ENABLED) {
        base = SDRAMFMC_BANK2_BASE;
        size = HYDRA_SDRAM_BANK2_SIZE_BYTES;
    }
    if (base == NULL || words == 0u || (uint64_t)words * 4u > size) {
        Memtest_Fail(report, MEMTEST_BAD_WINDOW, 0u, 0u, 0u, 0u);
        return MEMTEST_BAD_WINDOW;
    }
    return Memtest_Run(&ops, (void *)base, words, report);
}

#endif /* HYDRA_SDRAM_FMC */
