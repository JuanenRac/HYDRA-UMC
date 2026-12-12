/* =============================================================================
 * HYDRA-UMC - src/mcu_stm32h757/CM7/Cm7Bringup.c
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * The list of the start-up stages of the CM7; see Cm7Bringup.h and Common/cm7_bringup.h.
 * ========================================================================== */
#include "Cm7Bringup.h"

#if HYDRA_CM7_BRINGUP

#include "RccCm7.h"
#include "SdramFmc.h"
#include "platform_profile.h"

#if HYDRA_RCC_CM7
static int Cm7Bringup_Clock(void *ctx)
{
    (void)ctx;
    return RccCm7_Run();
}
#endif

#if HYDRA_SDRAM_FMC
static int Cm7Bringup_Sdram(void *ctx)
{
    (void)ctx;
    return SdramFmc_Start();
}
#endif

#if HYDRA_FDCAN1_START
#include "fdcan_plan.h"

/* the plan of the bit timing is made from the starting values of Common/fdcan_plan.h; they must be the ones of the profile, or the two sets of numbers would drift apart */
_Static_assert(FDCP_DEFAULT_KERNEL_HZ == HYDRA_STACK_BUS_KERNEL_CLOCK_HZ, "the plan of the stack bus starts from the kernel clock of the profile");
_Static_assert(FDCP_DEFAULT_BIT_RATE_BPS == HYDRA_STACK_BUS_BIT_RATE_BPS, "the plan of the stack bus starts from the bit rate of the profile");

static FDCAN_HandleTypeDef g_stack_bus;

FDCAN_HandleTypeDef *Cm7Bringup_StackBus(void)
{
    return &g_stack_bus;
}

/* FDCAN1 on PB8 (RX) and PB9 (TX), alternate function 9, from the net list of the board. The kernel clock (PLL2_Q) is chosen by the clock stage. The transceiver U14 has no
 * standby line in the profile, so none is driven. */
static int Cm7Bringup_StackBusRun(void *ctx)
{
    (void)ctx;
    FdcpConfig config;
    FdcpPlan plan;
    FdcanPlan_Defaults(&config);
    const int made = FdcanPlan_Make(&config, &plan);
    if (made != FDCP_OK) return CM7B_ERR_STACK_PLAN | made; /* no plan: no pin and no clock is touched */
    __HAL_RCC_GPIOB_CLK_ENABLE();
    __HAL_RCC_FDCAN_CLK_ENABLE();
    GPIO_InitTypeDef pins = {0};
    pins.Pin = GPIO_PIN_8 | GPIO_PIN_9;
    pins.Mode = GPIO_MODE_AF_PP;
    pins.Pull = GPIO_NOPULL;
    pins.Speed = GPIO_SPEED_FREQ_LOW;
    pins.Alternate = GPIO_AF9_FDCAN1;
    HAL_GPIO_Init(GPIOB, &pins);
    g_stack_bus.Instance = FDCAN1;
    const uint32_t faults = Fdcan1Start_Run(&g_stack_bus, &plan);
    return faults == FDS_OK ? 0 : (int)(CM7B_ERR_STACK_START | faults);
}
#endif

#if HYDRA_FRAM_I2C4_CM7
#include "i2c_plan.h"

static FramI2cBus_t g_fram_bus;

const FramI2cBus_t *Cm7Bringup_FramBus(void)
{
    return &g_fram_bus;
}

/* I2C4 for the F-RAM: the timing word comes from the plan of Common/i2c_plan.h (the starting values of config/i2c4.cfg) and a bus that no word fits is not started. */
static int Cm7Bringup_FramRun(void *ctx)
{
    (void)ctx;
    I2cpConfig config;
    I2cpPlan plan;
    I2cPlan_Defaults(&config);
    const int made = I2cPlan_Make(&config, &plan);
    if (made != I2CP_OK) return CM7B_ERR_FRAM_PLAN | made;
    return FramI2c4_Open(plan.timingr, NULL, NULL, &g_fram_bus) ? 0 : CM7B_ERR_FRAM_OPEN;
}
#endif

int Cm7Bringup_Start(Cm7BringupReport *report)
{
    Cm7Stage stages[CM7B_STAGE_COUNT];
    stages[CM7B_STAGE_CLOCK].ctx = NULL;
    stages[CM7B_STAGE_CLOCK].required = 1u;
    stages[CM7B_STAGE_CLOCK].needs = 0u;
    stages[CM7B_STAGE_CLOCK].run = NULL;
    stages[CM7B_STAGE_SDRAM].ctx = NULL;
    stages[CM7B_STAGE_SDRAM].required = 0u;
    stages[CM7B_STAGE_SDRAM].needs = 0u;
    stages[CM7B_STAGE_SDRAM].run = NULL;
    stages[CM7B_STAGE_STACK_BUS].ctx = NULL;
    stages[CM7B_STAGE_STACK_BUS].required = 0u;
    stages[CM7B_STAGE_STACK_BUS].needs = 0u;
    stages[CM7B_STAGE_STACK_BUS].run = NULL;
    stages[CM7B_STAGE_FRAM].ctx = NULL;
    stages[CM7B_STAGE_FRAM].required = 0u;
    stages[CM7B_STAGE_FRAM].needs = 0u;
    stages[CM7B_STAGE_FRAM].run = NULL;
#if HYDRA_RCC_CM7
    stages[CM7B_STAGE_CLOCK].run = Cm7Bringup_Clock;
    stages[CM7B_STAGE_SDRAM].needs = (uint16_t)(1u << CM7B_STAGE_CLOCK); /* the memory is started on the clock the first stage set up */
    stages[CM7B_STAGE_STACK_BUS].needs = (uint16_t)(1u << CM7B_STAGE_CLOCK); /* the kernel clock of FDCAN is the one the clock stage chose */
    stages[CM7B_STAGE_FRAM].needs = (uint16_t)(1u << CM7B_STAGE_CLOCK);      /* and the timing word of I2C4 is worked out for that clock */
#endif
#if HYDRA_FDCAN1_START
    stages[CM7B_STAGE_STACK_BUS].run = Cm7Bringup_StackBusRun;
#endif
#if HYDRA_FRAM_I2C4_CM7
    stages[CM7B_STAGE_FRAM].run = Cm7Bringup_FramRun;
#endif
#if HYDRA_SDRAM_FMC
    stages[CM7B_STAGE_SDRAM].run = Cm7Bringup_Sdram;
#endif
    return Cm7Bringup_Run(stages, CM7B_STAGE_COUNT, report);
}

#endif /* HYDRA_CM7_BRINGUP */
