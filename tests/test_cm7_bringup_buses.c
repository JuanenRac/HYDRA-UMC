/* =============================================================================
 * HYDRA-UMC Firmware - tests/test_cm7_bringup_buses.c
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * Host test of the list of start-up stages of the CM7 (src/mcu_stm32h757/CM7/Cm7Bringup.c) with all four stages built in: the clock set-up, the SDRAM, the stack bus (FDCAN1 on
 * PB8 and PB9, Fdcan1Start.c) and the bus of the F-RAM (I2C4, FramI2c4.c), against the register blocks and the HAL double of tests/stubs/h7bringupbus. Cases: everything works (the pins,
 * the numbers of the bit timing and the timing word reach the peripherals), a crystal that does not become ready (fatal: neither bus is touched), a stack bus that is refused at each
 * step (not fatal: the F-RAM still starts), an I2C4 that is refused (not fatal), both buses refused (the report keeps the first), and the handles that the stages leave for the gateway.
 * Evidence: simulator.
 *
 *   cc -std=c11 -Wall -Wextra -DHYDRA_PLATFORM_H757 -DHYDRA_CM7_BRINGUP=1 -DHYDRA_RCC_CM7=1 -DHYDRA_SDRAM_FMC=1 -DHYDRA_FDCAN1_START=1 -DHYDRA_FRAM_I2C4_CM7=1 \
 *      -Itests/stubs/h7bringupbus -Isrc/mcu_stm32h757/CM7 -Isrc/mcu_stm32h757/CM4 -Isrc/mcu_stm32h757/Common -o test_cm7_bringup_buses tests/test_cm7_bringup_buses.c \
 *      src/mcu_stm32h757/CM7/Cm7Bringup.c src/mcu_stm32h757/CM7/RccCm7.c src/mcu_stm32h757/CM7/SdramFmc.c src/mcu_stm32h757/CM7/Fdcan1Start.c src/mcu_stm32h757/CM7/FramI2c4.c
 */
#include <stdio.h>
#include <string.h>

#include "Cm7Bringup.h"
#include "RccCm7.h"
#include "SdramFmc.h"
#include "i2c_plan.h"

#if !HYDRA_CM7_BRINGUP || !HYDRA_RCC_CM7 || !HYDRA_SDRAM_FMC || !HYDRA_FDCAN1_START || !HYDRA_FRAM_I2C4_CM7
#error "this test is for the list of stages with its four units on: build it with -DHYDRA_CM7_BRINGUP=1 -DHYDRA_RCC_CM7=1 -DHYDRA_SDRAM_FMC=1 -DHYDRA_FDCAN1_START=1 -DHYDRA_FRAM_I2C4_CM7=1"
#endif

static int failures = 0;
#define CHECK(cond, msg) do { if (!(cond)) { printf("  FAIL: %s (line %d)\n", (msg), __LINE__); failures++; } } while (0)

RCC_TypeDef stub_rcc;
FLASH_TypeDef stub_flash;
PWR_TypeDef stub_pwr;
FMC_Bank5_6_TypeDef stub_fmc56;
FMC_Bank1_TypeDef stub_fmc1;
volatile uint32_t stub_sdram1[STUB_SDRAM_WORDS];
volatile uint32_t stub_sdram2[STUB_SDRAM_WORDS];
GPIO_TypeDef stub_gpiob;
GPIO_TypeDef stub_gpiod;
I2C_TypeDef stub_i2c4;
FDCAN_GlobalTypeDef stub_fdcan1;

static unsigned clock_seen[16];
static unsigned gpio_calls;
static GPIO_TypeDef *gpio_port_seen[4];
static GPIO_InitTypeDef gpio_seen[4];
static unsigned i2c_init_calls, fdcan_init_calls, fdcan_filter_calls, fdcan_global_calls, fdcan_start_calls;
static I2C_TypeDef *i2c_instance_seen;
static I2C_InitTypeDef i2c_init_seen;
static FDCAN_GlobalTypeDef *fdcan_instance_seen;
static FDCAN_InitTypeDef fdcan_init_seen;
static int fail_i2c_init, fail_fdcan_init, fail_fdcan_filter, fail_fdcan_start;

void stub_clock_enable(int which)
{
    if (which >= 0 && which < 16) clock_seen[which]++;
}

void HAL_GPIO_Init(GPIO_TypeDef *port, GPIO_InitTypeDef *init)
{
    if (gpio_calls < 4u) {
        gpio_port_seen[gpio_calls] = port;
        gpio_seen[gpio_calls] = *init;
    }
    gpio_calls++;
}

HAL_StatusTypeDef HAL_I2C_Init(I2C_HandleTypeDef *hi2c)
{
    i2c_init_calls++;
    i2c_instance_seen = hi2c->Instance;
    i2c_init_seen = hi2c->Init;
    return fail_i2c_init ? HAL_ERROR : HAL_OK;
}
HAL_StatusTypeDef HAL_I2C_Mem_Read(I2C_HandleTypeDef *hi2c, uint16_t device, uint16_t memory_address, uint16_t memory_size, uint8_t *data, uint16_t size, uint32_t timeout)
{
    (void)hi2c; (void)device; (void)memory_address; (void)memory_size; (void)data; (void)size; (void)timeout;
    return HAL_OK;
}
HAL_StatusTypeDef HAL_I2C_Mem_Write(I2C_HandleTypeDef *hi2c, uint16_t device, uint16_t memory_address, uint16_t memory_size, uint8_t *data, uint16_t size, uint32_t timeout)
{
    (void)hi2c; (void)device; (void)memory_address; (void)memory_size; (void)data; (void)size; (void)timeout;
    return HAL_OK;
}

HAL_StatusTypeDef HAL_FDCAN_Init(FDCAN_HandleTypeDef *h)
{
    fdcan_init_calls++;
    fdcan_instance_seen = h->Instance;
    fdcan_init_seen = h->Init;
    return fail_fdcan_init ? HAL_ERROR : HAL_OK;
}
HAL_StatusTypeDef HAL_FDCAN_ConfigFilter(FDCAN_HandleTypeDef *h, FDCAN_FilterTypeDef *f)
{
    (void)h; (void)f;
    fdcan_filter_calls++;
    return fail_fdcan_filter ? HAL_ERROR : HAL_OK;
}
HAL_StatusTypeDef HAL_FDCAN_ConfigGlobalFilter(FDCAN_HandleTypeDef *h, uint32_t a, uint32_t b, uint32_t c, uint32_t d)
{
    (void)h; (void)a; (void)b; (void)c; (void)d;
    fdcan_global_calls++;
    return HAL_OK;
}
HAL_StatusTypeDef HAL_FDCAN_Start(FDCAN_HandleTypeDef *h)
{
    (void)h;
    fdcan_start_calls++;
    return fail_fdcan_start ? HAL_ERROR : HAL_OK;
}
HAL_StatusTypeDef HAL_FDCAN_GetErrorCounters(FDCAN_HandleTypeDef *h, FDCAN_ErrorCountersTypeDef *c)
{
    (void)h; (void)c;
    return HAL_OK;
}

#define BCR1_PRESET 0x000030D2UL
#define ALL_READY (RCC_CR_HSERDY | RCC_CR_PLL1RDY | RCC_CR_PLL2RDY)

static void preset(uint32_t cr, int vos_ready)
{
    memset(&stub_rcc, 0, sizeof stub_rcc);
    memset(&stub_flash, 0, sizeof stub_flash);
    memset(&stub_pwr, 0, sizeof stub_pwr);
    memset(&stub_fmc56, 0, sizeof stub_fmc56);
    memset(&stub_fmc1, 0, sizeof stub_fmc1);
    stub_rcc.CR = cr;
    stub_rcc.CFGR = RCC_CFGR_SW_PLL1 << 3;
    stub_pwr.D3CR = vos_ready ? (1UL << 13) : 0UL;
    stub_fmc1.BTCR[0] = BCR1_PRESET;
    memset(clock_seen, 0, sizeof clock_seen);
    gpio_calls = 0u;
    memset(gpio_port_seen, 0, sizeof gpio_port_seen);
    memset(gpio_seen, 0, sizeof gpio_seen);
    i2c_init_calls = fdcan_init_calls = fdcan_filter_calls = fdcan_global_calls = fdcan_start_calls = 0u;
    i2c_instance_seen = NULL;
    fdcan_instance_seen = NULL;
    memset(&i2c_init_seen, 0, sizeof i2c_init_seen);
    memset(&fdcan_init_seen, 0, sizeof fdcan_init_seen);
    fail_i2c_init = fail_fdcan_init = fail_fdcan_filter = fail_fdcan_start = 0;
}

#define BUS_BITS ((1u << CM7B_STAGE_STACK_BUS) | (1u << CM7B_STAGE_FRAM))
#define ALL_BITS (BUS_BITS | (1u << CM7B_STAGE_CLOCK) | (1u << CM7B_STAGE_SDRAM))
/* the stages of the peripherals are not built into this program: they are skipped, which is not a failure */
#define EVERY_BIT ((1u << CM7B_STAGE_COUNT) - 1u)
#define UNBUILT_BITS (EVERY_BIT & ~ALL_BITS)

int main(void)
{
    Cm7BringupReport rep;
    I2cpConfig i2c_config;
    I2cpPlan i2c_plan;
    I2cPlan_Defaults(&i2c_config);
    CHECK(I2cPlan_Make(&i2c_config, &i2c_plan) == I2CP_OK && i2c_plan.timingr != 0u, "the timing word the stage must use");

    preset(ALL_READY, 1);
    CHECK(Cm7Bringup_Start(&rep) == 0, "the start-up with everything ready succeeds");
    CHECK(rep.ok == ALL_BITS && rep.failed == 0u && rep.skipped == UNBUILT_BITS && !rep.fatal && rep.first_failed == CM7B_NO_STAGE, "the four stages worked");
    CHECK(gpio_calls == 2u && gpio_port_seen[0] == GPIOB && gpio_port_seen[1] == GPIOD, "the pins of FDCAN1 on port B and of I2C4 on port D were set up, nothing else");
    CHECK(gpio_seen[0].Pin == (GPIO_PIN_8 | GPIO_PIN_9) && gpio_seen[0].Mode == GPIO_MODE_AF_PP && gpio_seen[0].Alternate == GPIO_AF9_FDCAN1, "PB8 and PB9 are alternate function 9, push-pull");
    CHECK(gpio_seen[0].Pull == GPIO_NOPULL, "the pins of FDCAN1 have no internal pull");
    CHECK(clock_seen[STUB_CLOCK_GPIOB] == 1u && clock_seen[STUB_CLOCK_FDCAN] == 1u && clock_seen[STUB_CLOCK_GPIOD] == 1u && clock_seen[STUB_CLOCK_I2C4] == 1u, "each peripheral clock was switched on once");
    CHECK(fdcan_instance_seen == FDCAN1 && fdcan_init_calls == 1u && fdcan_filter_calls == 2u && fdcan_global_calls == 1u && fdcan_start_calls == 1u, "FDCAN1 was initialised, filtered and started once");
    CHECK(fdcan_init_seen.NominalPrescaler == HYDRA_STACK_BUS_PRESCALER && fdcan_init_seen.NominalTimeSeg1 == HYDRA_STACK_BUS_TIME_SEG1 && fdcan_init_seen.NominalTimeSeg2 == HYDRA_STACK_BUS_TIME_SEG2
          && fdcan_init_seen.NominalSyncJumpWidth == HYDRA_STACK_BUS_SYNC_JUMP_WIDTH, "the bit timing is the one of the platform profile");
    CHECK(i2c_init_calls == 1u && i2c_instance_seen == I2C4 && i2c_init_seen.Timing == i2c_plan.timingr, "I2C4 got the timing word of the plan");
    CHECK(Cm7Bringup_StackBus() != NULL && Cm7Bringup_StackBus()->Instance == FDCAN1, "the stack-bus handle is FDCAN1");
    CHECK(Cm7Bringup_FramBus() != NULL && Cm7Bringup_FramBus()->transfer == FramI2c4_Transfer, "the F-RAM bus has its transfer function");

    preset(0UL, 1);
    CHECK(Cm7Bringup_Start(&rep) == 1, "a crystal that does not become ready is fatal");
    CHECK(rep.fatal == 1u && rep.failed == (1u << CM7B_STAGE_CLOCK) && rep.skipped == (EVERY_BIT & ~(1u << CM7B_STAGE_CLOCK)) && rep.ok == 0u, "the clock failed and the rest was skipped");
    CHECK(gpio_calls == 0u && fdcan_init_calls == 0u && i2c_init_calls == 0u && clock_seen[STUB_CLOCK_GPIOB] == 0u && clock_seen[STUB_CLOCK_I2C4] == 0u, "neither bus was touched");

    preset(ALL_READY, 1);
    fail_fdcan_init = 1;
    CHECK(Cm7Bringup_Start(&rep) == 0, "a stack bus that the HAL refuses is not fatal");
    CHECK(rep.failed == (1u << CM7B_STAGE_STACK_BUS) && (rep.ok & (1u << CM7B_STAGE_FRAM)) != 0u && rep.first_failed == CM7B_STAGE_STACK_BUS, "the stack bus failed and the F-RAM still started");
    CHECK(rep.first_error == (int)(CM7B_ERR_STACK_START | FDS_FAULT_INIT), "the error says the initialisation was refused");
    CHECK(fdcan_filter_calls == 0u && fdcan_start_calls == 0u, "a refused initialisation sets no filter and does not start");

    preset(ALL_READY, 1);
    fail_fdcan_filter = 1;
    CHECK(Cm7Bringup_Start(&rep) == 0 && rep.first_error == (int)(CM7B_ERR_STACK_START | FDS_FAULT_FILTER), "a refused filter is reported");
    CHECK(fdcan_start_calls == 0u, "a refused filter never starts the bus");

    preset(ALL_READY, 1);
    fail_fdcan_start = 1;
    CHECK(Cm7Bringup_Start(&rep) == 0 && rep.first_error == (int)(CM7B_ERR_STACK_START | FDS_FAULT_START), "a start that fails is reported");

    preset(ALL_READY, 1);
    fail_i2c_init = 1;
    CHECK(Cm7Bringup_Start(&rep) == 0, "an I2C4 that the HAL refuses is not fatal");
    CHECK(rep.failed == (1u << CM7B_STAGE_FRAM) && (rep.ok & (1u << CM7B_STAGE_STACK_BUS)) != 0u && rep.first_error == CM7B_ERR_FRAM_OPEN, "the F-RAM failed and the stack bus still started");

    preset(ALL_READY, 1);
    fail_fdcan_start = 1;
    fail_i2c_init = 1;
    CHECK(Cm7Bringup_Start(&rep) == 0 && rep.failed == BUS_BITS && rep.first_failed == CM7B_STAGE_STACK_BUS, "with both buses refused the report keeps the first stage that failed");
    CHECK((rep.ok & (1u << CM7B_STAGE_CLOCK)) != 0u && (rep.ok & (1u << CM7B_STAGE_SDRAM)) != 0u, "the clock and the memory are still ok");

    CHECK(Cm7Bringup_Start(NULL) == -1, "a missing report is refused");

    if (failures) {
        printf("cm7_bringup_buses: %d check(s) failed\n", failures);
        return 1;
    }
    printf("cm7_bringup_buses host logic tests passed\n");
    return 0;
}
