/* =============================================================================
 * HYDRA-UMC - src/mcu_stm32h757/CM7/Cm7Bringup.c
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * The list of the start-up stages of the CM7; see Cm7Bringup.h and Common/cm7_bringup.h.
 * ========================================================================== */
#include "Cm7Bringup.h"

#ifndef HYDRA_ESTOP_CM7
#define HYDRA_ESTOP_CM7 0 /* 1: the CM7 runs the stop emitter (EstopCm7.h) */
#endif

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
#if HYDRA_ESTOP_CM7
    FdcanPlan_AddStopReceive(&plan); /* the frames of the stop go to RX FIFO1, which the stop emitter reads */
#endif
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

#if HYDRA_FDCAN2_START
#if !HYDRA_FDCAN1_START
#error "the field bus starts with the code of FDCAN1: build it with HYDRA_FDCAN1_START=1"
#endif

/* The one filter of the field bus, as in config/fdcan2.cfg (tests/test_gateway_field.py keeps them equal): a mask of 0 takes every standard id until the ids of the tool head are fixed. */
#define CM7B_FIELD_FILTER_ID 0x000UL
#define CM7B_FIELD_FILTER_MASK 0x000UL

static FDCAN_HandleTypeDef g_field_bus;

FDCAN_HandleTypeDef *Cm7Bringup_FieldBus(void)
{
    return &g_field_bus;
}

/* FDCAN2 on PB12 (RX) and PB13 (TX), alternate function 9. Its plan is the one of FDCAN1 (the same bit timing from the same starting values) placed after it in the message RAM; a
 * plan that does not fit leaves the pins and the clock alone. The transceiver is isolated and has no standby line in the profile, so none is driven. */
static int Cm7Bringup_FieldBusRun(void *ctx)
{
    (void)ctx;
    FdcpConfig config;
    FdcpPlan first;
    FdcpPlan plan;
    FdcanPlan_Defaults(&config);
    int made = FdcanPlan_Make(&config, &first);
#if HYDRA_ESTOP_CM7
    if (made == FDCP_OK) FdcanPlan_AddStopReceive(&first); /* the field bus is placed after what the stack bus really uses of the message RAM */
#endif
    if (made == FDCP_OK) made = FdcanPlan_MakeField(&config, CM7B_FIELD_FILTER_ID, CM7B_FIELD_FILTER_MASK, &first, &plan);
    if (made != FDCP_OK) return CM7B_ERR_FIELD_PLAN | made;
    __HAL_RCC_GPIOB_CLK_ENABLE();
    __HAL_RCC_FDCAN_CLK_ENABLE();
    GPIO_InitTypeDef pins = {0};
    pins.Pin = GPIO_PIN_12 | GPIO_PIN_13;
    pins.Mode = GPIO_MODE_AF_PP;
    pins.Pull = GPIO_NOPULL;
    pins.Speed = GPIO_SPEED_FREQ_LOW;
    pins.Alternate = GPIO_AF9_FDCAN2;
    HAL_GPIO_Init(GPIOB, &pins);
    g_field_bus.Instance = FDCAN2;
    const uint32_t faults = Fdcan1Start_Run(&g_field_bus, &plan);
    return faults == FDS_OK ? 0 : (int)(CM7B_ERR_FIELD_START | faults);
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

#if HYDRA_ADC_CM7
/* The starting values of config/adc.cfg (16 bits, 8 conversions averaged, 10 ms, sample time code 1 = 64.5 cycles); tests/test_cm7_bringup_stages.py keeps them equal. */
static const AdcpConfig CM7B_ADC_CONFIG = {3300u, 16u, 8u, 10u, 1u};

/* The three ADCs are started one after the other; the first one that is refused ends the stage with its number in the error. */
static int Cm7Bringup_AdcRun(void *ctx)
{
    (void)ctx;
    for (uint8_t adc = 1u; adc <= 3u; adc++) {
        const int rc = AdcReader_Open(adc, &CM7B_ADC_CONFIG);
        if (rc != ADCR_OK) return CM7B_ERR_ADC | ((int)adc << 4) | rc;
    }
    return 0;
}
#endif

#if HYDRA_DAC_CM7
/* The starting values of config/dac.cfg: reference 3.3 V, gain 186/61, both outputs capped at 9.9 V. */
static const DacpConfig CM7B_DAC_CONFIG = {3300u, 186u, 61u, {9900u, 9900u}};

/* DacOut_Open already writes code 0 before it starts each output; the stage then asks for 0 V on both outputs, so that nothing but 0 V is ever asked for at start-up. */
static int Cm7Bringup_DacRun(void *ctx)
{
    (void)ctx;
    int rc = DacOut_Open(&CM7B_DAC_CONFIG);
    if (rc != DACO_OK) return CM7B_ERR_DAC | rc;
    for (unsigned channel = 1u; channel <= DACP_CHANNELS; channel++) {
        rc = DacOut_SetMillivolts(channel, 0u);
        if (rc != DACO_OK) return CM7B_ERR_DAC | rc;
    }
    return 0;
}
#endif

#if HYDRA_I2C_BUSES_CM7
#include "i2c_plan.h"

/* The starting values of the three buses of config/i2c_buses.cfg: the kernel clock is the one of the APB1 of the tree; the touch controller bus runs at 400 kHz. */
static const I2cpConfig CM7B_I2C_CONFIG[I2CB_COUNT] = {
    {100000000u, 100000u, 400u, 100u, 1u, 0u},
    {100000000u, 400000u, 200u, 50u, 1u, 0u},
    {100000000u, 100000u, 400u, 100u, 1u, 0u},
};

/* Each bus gets the timing word of its own plan (no word, no peripheral); the first bus that fails ends the stage. */
static int Cm7Bringup_I2cRun(void *ctx)
{
    (void)ctx;
    for (unsigned bus = 0u; bus < I2CB_COUNT; bus++) {
        I2cpPlan plan;
        const int made = I2cPlan_Make(&CM7B_I2C_CONFIG[bus], &plan);
        if (made != I2CP_OK) return CM7B_ERR_I2C_PLAN | (int)(bus << 4) | made;
        if (!I2cBuses_Open(bus, plan.timingr)) return CM7B_ERR_I2C_OPEN | (int)bus;
    }
    return 0;
}
#endif

#if HYDRA_TMC_CARD_SPI6
/* A busy wait of the core, from the clock of the profile: about 4 cycles for a turn of the loop. */
static void Cm7Bringup_DelayUs(uint32_t microseconds)
{
    volatile uint32_t turns = microseconds * (HYDRA_CLOCK_SYSCLK_HZ / 4000000UL);
    while (turns != 0u) turns--;
}

/* The starting values of config/tmc_card.cfg: 5 us for the select lines to settle, 20 ms for one datagram. */
static int Cm7Bringup_Spi6Run(void *ctx)
{
    (void)ctx;
    const TmcCardSpi6Config config = {5u, 20u, Cm7Bringup_DelayUs};
    return TmcCardSpi6_Init(&config) ? 0 : CM7B_ERR_SPI6;
}
#endif

#if HYDRA_USB_HOST_CM7
/* The starting values of config/usb_host.cfg: 8 host channels, VBUS sensed on PA9, no start-of-frame pin, interrupt priority 5. */
static const UsbpConfig CM7B_USB_CONFIG = {8u, 1u, 0u, 5u};

static int Cm7Bringup_UsbRun(void *ctx)
{
    (void)ctx;
    const int rc = UsbHostFs_Open(&CM7B_USB_CONFIG);
    return rc == USBH_OK ? 0 : CM7B_ERR_USB | rc;
}
#endif

#if HYDRA_DSI_HOST
/* The link of the panel as in config/panel.cfg and config/display.cfg: 2 lanes at 600 Mbit/s, 16 bits, 60 Hz, 1280 by 720 with the porches of the display. The reset of the panel and
 * its init table are not part of this stage (Common/panel_start.h). */
static const DsipConfig CM7B_DSI_CONFIG = {25000000UL, 2u, 600000UL, 5u, 16u, 60u, 1280u, 720u, 4u, 60u, 60u, 4u, 16u, 16u};

static int Cm7Bringup_DsiRun(void *ctx)
{
    (void)ctx;
    DsipPlan plan;
    const int made = DsiPlan_Make(&CM7B_DSI_CONFIG, &plan);
    if (made != DSIP_OK) return CM7B_ERR_DSI_PLAN | made; /* no plan: the host is not touched */
    const int rc = DsiHost_Open(&CM7B_DSI_CONFIG, &plan);
    return rc == DSIH_OK ? 0 : CM7B_ERR_DSI_OPEN | rc;
}
#endif

#if HYDRA_PIN_HASH_CM7
static int Cm7Bringup_HashRun(void *ctx)
{
    (void)ctx;
    return HashCm7_Init() ? 0 : CM7B_ERR_HASH; /* HashCm7_Init answers 1 when it is ready */
}
#endif

#if HYDRA_PIN_BENCH_CM7
/* Only the cycle counter is switched on here; the bench itself (PinBenchCm7_Run) is run by whoever asks for it. */
static int Cm7Bringup_PinBenchRun(void *ctx)
{
    (void)ctx;
    DwtCycles_Enable();
    return 0;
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
    stages[CM7B_STAGE_ADC].ctx = NULL;
    stages[CM7B_STAGE_ADC].required = 0u;
    stages[CM7B_STAGE_ADC].needs = 0u;
    stages[CM7B_STAGE_ADC].run = NULL;
    stages[CM7B_STAGE_DAC].ctx = NULL;
    stages[CM7B_STAGE_DAC].required = 0u;
    stages[CM7B_STAGE_DAC].needs = 0u;
    stages[CM7B_STAGE_DAC].run = NULL;
    stages[CM7B_STAGE_I2C_BUSES].ctx = NULL;
    stages[CM7B_STAGE_I2C_BUSES].required = 0u;
    stages[CM7B_STAGE_I2C_BUSES].needs = 0u;
    stages[CM7B_STAGE_I2C_BUSES].run = NULL;
    stages[CM7B_STAGE_SPI6].ctx = NULL;
    stages[CM7B_STAGE_SPI6].required = 0u;
    stages[CM7B_STAGE_SPI6].needs = 0u;
    stages[CM7B_STAGE_SPI6].run = NULL;
    stages[CM7B_STAGE_USB_HOST].ctx = NULL;
    stages[CM7B_STAGE_USB_HOST].required = 0u;
    stages[CM7B_STAGE_USB_HOST].needs = 0u;
    stages[CM7B_STAGE_USB_HOST].run = NULL;
    stages[CM7B_STAGE_DSI].ctx = NULL;
    stages[CM7B_STAGE_DSI].required = 0u;
    stages[CM7B_STAGE_DSI].needs = 0u;
    stages[CM7B_STAGE_DSI].run = NULL;
    stages[CM7B_STAGE_HASH].ctx = NULL;
    stages[CM7B_STAGE_HASH].required = 0u;
    stages[CM7B_STAGE_HASH].needs = 0u;
    stages[CM7B_STAGE_HASH].run = NULL;
    stages[CM7B_STAGE_PIN_BENCH].ctx = NULL;
    stages[CM7B_STAGE_PIN_BENCH].required = 0u;
    stages[CM7B_STAGE_PIN_BENCH].needs = 0u;
    stages[CM7B_STAGE_PIN_BENCH].run = NULL;
    stages[CM7B_STAGE_FIELD_BUS].ctx = NULL;
    stages[CM7B_STAGE_FIELD_BUS].required = 0u;
    stages[CM7B_STAGE_FIELD_BUS].needs = 0u;
    stages[CM7B_STAGE_FIELD_BUS].run = NULL;
#if HYDRA_RCC_CM7
    stages[CM7B_STAGE_CLOCK].run = Cm7Bringup_Clock;
    stages[CM7B_STAGE_SDRAM].needs = (uint16_t)(1u << CM7B_STAGE_CLOCK); /* the memory is started on the clock the first stage set up */
    stages[CM7B_STAGE_STACK_BUS].needs = (uint16_t)(1u << CM7B_STAGE_CLOCK); /* the kernel clock of FDCAN is the one the clock stage chose */
    stages[CM7B_STAGE_FRAM].needs = (uint16_t)(1u << CM7B_STAGE_CLOCK);      /* and the timing word of I2C4 is worked out for that clock */
    /* every peripheral that follows is clocked or divided from the tree the clock stage set up */
    stages[CM7B_STAGE_ADC].needs = (uint16_t)(1u << CM7B_STAGE_CLOCK);
    stages[CM7B_STAGE_DAC].needs = (uint16_t)(1u << CM7B_STAGE_CLOCK);
    stages[CM7B_STAGE_I2C_BUSES].needs = (uint16_t)(1u << CM7B_STAGE_CLOCK);
    stages[CM7B_STAGE_SPI6].needs = (uint16_t)(1u << CM7B_STAGE_CLOCK);
    stages[CM7B_STAGE_USB_HOST].needs = (uint16_t)(1u << CM7B_STAGE_CLOCK);
    stages[CM7B_STAGE_DSI].needs = (uint16_t)(1u << CM7B_STAGE_CLOCK);
    stages[CM7B_STAGE_HASH].needs = (uint16_t)(1u << CM7B_STAGE_CLOCK);
    stages[CM7B_STAGE_PIN_BENCH].needs = (uint16_t)(1u << CM7B_STAGE_CLOCK);
    stages[CM7B_STAGE_FIELD_BUS].needs = (uint16_t)(1u << CM7B_STAGE_CLOCK); /* the kernel clock of FDCAN2 is the one of FDCAN1 */
#endif
#if HYDRA_FDCAN1_START
    stages[CM7B_STAGE_STACK_BUS].run = Cm7Bringup_StackBusRun;
#endif
#if HYDRA_FDCAN2_START
    stages[CM7B_STAGE_FIELD_BUS].run = Cm7Bringup_FieldBusRun;
#endif
#if HYDRA_FRAM_I2C4_CM7
    stages[CM7B_STAGE_FRAM].run = Cm7Bringup_FramRun;
#endif
#if HYDRA_SDRAM_FMC
    stages[CM7B_STAGE_SDRAM].run = Cm7Bringup_Sdram;
#endif
#if HYDRA_ADC_CM7
    stages[CM7B_STAGE_ADC].run = Cm7Bringup_AdcRun;
#endif
#if HYDRA_DAC_CM7
    stages[CM7B_STAGE_DAC].run = Cm7Bringup_DacRun;
#endif
#if HYDRA_I2C_BUSES_CM7
    stages[CM7B_STAGE_I2C_BUSES].run = Cm7Bringup_I2cRun;
#endif
#if HYDRA_TMC_CARD_SPI6
    stages[CM7B_STAGE_SPI6].run = Cm7Bringup_Spi6Run;
#endif
#if HYDRA_USB_HOST_CM7
    stages[CM7B_STAGE_USB_HOST].run = Cm7Bringup_UsbRun;
#endif
#if HYDRA_DSI_HOST
    stages[CM7B_STAGE_DSI].run = Cm7Bringup_DsiRun;
#endif
#if HYDRA_PIN_HASH_CM7
    stages[CM7B_STAGE_HASH].run = Cm7Bringup_HashRun;
#endif
#if HYDRA_PIN_BENCH_CM7
    stages[CM7B_STAGE_PIN_BENCH].run = Cm7Bringup_PinBenchRun;
#endif
    return Cm7Bringup_Run(stages, CM7B_STAGE_COUNT, report);
}

#endif /* HYDRA_CM7_BRINGUP */
