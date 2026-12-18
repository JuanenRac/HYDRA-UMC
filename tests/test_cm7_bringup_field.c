/* =============================================================================
 * HYDRA-UMC Firmware - tests/test_cm7_bringup_field.c
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * Host test of the stage of the field bus in the list of start-up stages of the CM7 (src/mcu_stm32h757/CM7/Cm7Bringup.c) built with the clock, the stack bus (FDCAN1) and the field
 * bus (FDCAN2 on PB12 and PB13), against the register blocks and the HAL double of tests/stubs/h7bringupbus. Cases: everything works (the pins, the bit timing and the place of FDCAN2
 * in the shared message RAM after FDCAN1, the one filter), a crystal that does not become ready (fatal: neither bus is touched), a field bus that is refused at each step (not fatal:
 * the stack bus is still up), a stack bus that is refused (not fatal: the field bus still starts), and the handle that the stage leaves for the gateway. Evidence: simulator.
 *
 *   cc -std=c11 -Wall -Wextra -DHYDRA_PLATFORM_H757 -DHYDRA_CM7_BRINGUP=1 -DHYDRA_RCC_CM7=1 -DHYDRA_FDCAN1_START=1 -DHYDRA_FDCAN2_START=1 -Itests/stubs/h7bringupbus \
 *      -Isrc/mcu_stm32h757/CM7 -Isrc/mcu_stm32h757/CM4 -Isrc/mcu_stm32h757/Common -o test_cm7_bringup_field tests/test_cm7_bringup_field.c \
 *      src/mcu_stm32h757/CM7/Cm7Bringup.c src/mcu_stm32h757/CM7/RccCm7.c src/mcu_stm32h757/CM7/Fdcan1Start.c
 */
#include <stdio.h>
#include <string.h>

#include "Cm7Bringup.h"
#include "RccCm7.h"
#include "fdcan_plan.h"
#include "platform_profile.h"

#if !HYDRA_CM7_BRINGUP || !HYDRA_RCC_CM7 || !HYDRA_FDCAN1_START || !HYDRA_FDCAN2_START
#error "this test is for the list of stages with the two buses on: build it with -DHYDRA_CM7_BRINGUP=1 -DHYDRA_RCC_CM7=1 -DHYDRA_FDCAN1_START=1 -DHYDRA_FDCAN2_START=1"
#endif

static int failures = 0;
#define CHECK(cond, msg) do { if (!(cond)) { printf("  FAIL: %s (line %d)\n", (msg), __LINE__); failures++; } } while (0)

RCC_TypeDef stub_rcc;
FLASH_TypeDef stub_flash;
PWR_TypeDef stub_pwr;
GPIO_TypeDef stub_gpiob;
FDCAN_GlobalTypeDef stub_fdcan1;
FDCAN_GlobalTypeDef stub_fdcan2;

static unsigned clock_seen[16];
static unsigned gpio_calls;
static GPIO_TypeDef *gpio_port_seen[4];
static GPIO_InitTypeDef gpio_seen[4];
static unsigned fdcan_init_calls, fdcan_filter_calls, fdcan_global_calls, fdcan_start_calls;
static FDCAN_GlobalTypeDef *fdcan_instance_seen[4];
static FDCAN_InitTypeDef fdcan_init_seen[4];
static FDCAN_FilterTypeDef fdcan_filter_seen[8];
/* the number (1 = the first, FDCAN1; 2 = the second, FDCAN2) of the call that the double refuses; 0: none */
static unsigned fail_init_on, fail_filter_on, fail_start_on;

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

HAL_StatusTypeDef HAL_FDCAN_Init(FDCAN_HandleTypeDef *h)
{
    if (fdcan_init_calls < 4u) {
        fdcan_instance_seen[fdcan_init_calls] = h->Instance;
        fdcan_init_seen[fdcan_init_calls] = h->Init;
    }
    fdcan_init_calls++;
    return fail_init_on == fdcan_init_calls ? HAL_ERROR : HAL_OK;
}
HAL_StatusTypeDef HAL_FDCAN_ConfigFilter(FDCAN_HandleTypeDef *h, FDCAN_FilterTypeDef *f)
{
    (void)h;
    if (fdcan_filter_calls < 8u) fdcan_filter_seen[fdcan_filter_calls] = *f;
    fdcan_filter_calls++;
    return fail_filter_on != 0u && fail_filter_on == fdcan_init_calls ? HAL_ERROR : HAL_OK;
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
    return fail_start_on != 0u && fail_start_on == fdcan_start_calls ? HAL_ERROR : HAL_OK;
}
HAL_StatusTypeDef HAL_FDCAN_GetErrorCounters(FDCAN_HandleTypeDef *h, FDCAN_ErrorCountersTypeDef *c)
{
    (void)h; (void)c;
    return HAL_OK;
}

#define ALL_READY (RCC_CR_HSERDY | RCC_CR_PLL1RDY | RCC_CR_PLL2RDY)

static void preset(uint32_t cr)
{
    memset(&stub_rcc, 0, sizeof stub_rcc);
    memset(&stub_flash, 0, sizeof stub_flash);
    memset(&stub_pwr, 0, sizeof stub_pwr);
    stub_rcc.CR = cr;
    stub_rcc.CFGR = RCC_CFGR_SW_PLL1 << 3;
    stub_pwr.D3CR = 1UL << 13;
    memset(clock_seen, 0, sizeof clock_seen);
    gpio_calls = 0u;
    memset(gpio_port_seen, 0, sizeof gpio_port_seen);
    memset(gpio_seen, 0, sizeof gpio_seen);
    fdcan_init_calls = fdcan_filter_calls = fdcan_global_calls = fdcan_start_calls = 0u;
    memset(fdcan_instance_seen, 0, sizeof fdcan_instance_seen);
    memset(fdcan_init_seen, 0, sizeof fdcan_init_seen);
    memset(fdcan_filter_seen, 0, sizeof fdcan_filter_seen);
    fail_init_on = fail_filter_on = fail_start_on = 0u;
}

#define BUS_BITS ((1u << CM7B_STAGE_STACK_BUS) | (1u << CM7B_STAGE_FIELD_BUS))
#define ALL_BITS (BUS_BITS | (1u << CM7B_STAGE_CLOCK))
/* the other stages are not built into this program: they are skipped, which is not a failure */
#define EVERY_BIT ((1u << CM7B_STAGE_COUNT) - 1u)
#define UNBUILT_BITS (EVERY_BIT & ~ALL_BITS)

int main(void)
{
    Cm7BringupReport rep;
    FdcpConfig config;
    FdcpPlan first, field;
    FdcanPlan_Defaults(&config);
    CHECK(FdcanPlan_Make(&config, &first) == FDCP_OK && FdcanPlan_MakeField(&config, 0x000UL, 0x000UL, &first, &field) == FDCP_OK && field.ram_offset > 0u, "the plan the stage must use");

    preset(ALL_READY);
    CHECK(Cm7Bringup_Start(&rep) == 0, "the start-up with everything ready succeeds");
    CHECK(rep.ok == ALL_BITS && rep.failed == 0u && rep.skipped == UNBUILT_BITS && !rep.fatal && rep.first_failed == CM7B_NO_STAGE, "the clock and the two buses worked");
    CHECK(gpio_calls == 2u && gpio_port_seen[0] == GPIOB && gpio_port_seen[1] == GPIOB, "the pins of both controllers are on port B, nothing else was set up");
    CHECK(gpio_seen[0].Pin == (GPIO_PIN_8 | GPIO_PIN_9) && gpio_seen[0].Alternate == GPIO_AF9_FDCAN1, "PB8 and PB9 stay FDCAN1");
    CHECK(gpio_seen[1].Pin == (GPIO_PIN_12 | GPIO_PIN_13) && gpio_seen[1].Mode == GPIO_MODE_AF_PP && gpio_seen[1].Alternate == GPIO_AF9_FDCAN2 && gpio_seen[1].Pull == GPIO_NOPULL, "PB12 and PB13 are alternate function 9 of FDCAN2, push-pull, no pull");
    CHECK(fdcan_instance_seen[0] == FDCAN1 && fdcan_instance_seen[1] == FDCAN2 && fdcan_init_calls == 2u && fdcan_global_calls == 2u && fdcan_start_calls == 2u, "FDCAN1 then FDCAN2 were initialised and started once each");
    CHECK(fdcan_filter_calls == 3u && fdcan_filter_seen[2].FilterID1 == 0x000UL && fdcan_filter_seen[2].FilterID2 == 0x000UL && fdcan_init_seen[1].StdFiltersNbr == 1u, "FDCAN2 has the one filter of config/fdcan2.cfg");
    CHECK(fdcan_init_seen[0].MessageRAMOffset == first.ram_offset && fdcan_init_seen[1].MessageRAMOffset == field.ram_offset && field.ram_offset >= FdcanPlan_RamWords(&first), "FDCAN2 sits after FDCAN1 in the message RAM");
    CHECK(fdcan_init_seen[1].NominalPrescaler == HYDRA_STACK_BUS_PRESCALER && fdcan_init_seen[1].NominalTimeSeg1 == HYDRA_STACK_BUS_TIME_SEG1 && fdcan_init_seen[1].NominalTimeSeg2 == HYDRA_STACK_BUS_TIME_SEG2, "the bit timing of the field bus is the one of the platform profile");
    CHECK(clock_seen[STUB_CLOCK_FDCAN] == 2u && Cm7Bringup_FieldBus() != NULL && Cm7Bringup_FieldBus()->Instance == FDCAN2 && Cm7Bringup_StackBus()->Instance == FDCAN1, "the handles the stages leave for the gateway");

    preset(0UL);
    CHECK(Cm7Bringup_Start(&rep) == 1 && rep.fatal == 1u && rep.failed == (1u << CM7B_STAGE_CLOCK) && rep.ok == 0u, "a crystal that does not become ready is fatal");
    CHECK((rep.skipped & (1u << CM7B_STAGE_FIELD_BUS)) != 0u && gpio_calls == 0u && fdcan_init_calls == 0u, "the field bus was skipped and nothing was touched");

    preset(ALL_READY);
    fail_init_on = 2u;
    CHECK(Cm7Bringup_Start(&rep) == 0, "a field bus that the HAL refuses is not fatal");
    CHECK(rep.failed == (1u << CM7B_STAGE_FIELD_BUS) && (rep.ok & (1u << CM7B_STAGE_STACK_BUS)) != 0u && rep.first_failed == CM7B_STAGE_FIELD_BUS, "the field bus failed and the stack bus is up");
    CHECK(rep.first_error == (int)(CM7B_ERR_FIELD_START | FDS_FAULT_INIT) && fdcan_filter_calls == 2u && fdcan_start_calls == 1u, "the error says the initialisation was refused and nothing more was done");

    preset(ALL_READY);
    fail_filter_on = 2u;
    CHECK(Cm7Bringup_Start(&rep) == 0 && rep.first_error == (int)(CM7B_ERR_FIELD_START | FDS_FAULT_FILTER) && fdcan_start_calls == 1u, "a refused filter is reported and the field bus is never started");

    preset(ALL_READY);
    fail_start_on = 2u;
    CHECK(Cm7Bringup_Start(&rep) == 0 && rep.first_error == (int)(CM7B_ERR_FIELD_START | FDS_FAULT_START) && rep.failed == (1u << CM7B_STAGE_FIELD_BUS), "a start that fails is reported");

    preset(ALL_READY);
    fail_init_on = 1u;
    CHECK(Cm7Bringup_Start(&rep) == 0 && rep.failed == (1u << CM7B_STAGE_STACK_BUS) && (rep.ok & (1u << CM7B_STAGE_FIELD_BUS)) != 0u, "a stack bus that is refused does not stop the field bus");
    CHECK(rep.first_error == (int)(CM7B_ERR_STACK_START | FDS_FAULT_INIT), "and the report keeps the first failure");

    CHECK(Cm7Bringup_Start(NULL) == -1, "a missing report is refused");

    if (failures) {
        printf("cm7_bringup_field: %d check(s) failed\n", failures);
        return 1;
    }
    printf("cm7_bringup_field host logic tests passed\n");
    return 0;
}
