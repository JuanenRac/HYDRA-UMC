/* =============================================================================
 * HYDRA-UMC Firmware - tests/test_sdram_fmc_pins.c
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * Host test of the pins of the FMC in the SDRAM driver of the CM7 (src/mcu_stm32h757/CM7/SdramFmc.c with HYDRA_SDRAM_FMC_PINS=1) against a double of the HAL (tests/stubs/h7fmcpins): the
 * double records every clock enable and every call that gives pins their alternate function. It checks, for bank 1 alone (the default) and for both banks (-DHYDRA_SDRAM_BANK2_ENABLED=1,
 * picked by -DTEST_CASE), that exactly the ports of the plan are switched on and set up, each with its mask, the alternate function 12 of the FMC, no pull and the fastest edge, that the port
 * is the one at its place in the bank of ports, that the pins are set up BEFORE the clock of the FMC is switched on and the controller is started, and that the start-up still returns 0.
 * Evidence: simulator.
 *
 *   cc -std=c11 -Wall -Wextra -Werror -DHYDRA_PLATFORM_H757 -DHYDRA_SDRAM_FMC=1 -DHYDRA_SDRAM_FMC_PINS=1 -DTEST_CASE=1 -Itests/stubs/h7fmcpins -Isrc/mcu_stm32h757/CM7 \\
 *      -Isrc/mcu_stm32h757/Common -o test_sdram_fmc_pins tests/test_sdram_fmc_pins.c src/mcu_stm32h757/CM7/SdramFmc.c
 */
#include <stdio.h>
#include <string.h>

#include "SdramFmc.h"

#if !HYDRA_SDRAM_FMC || !HYDRA_SDRAM_FMC_PINS
#error "this test is for the SDRAM driver with its pins: build it with -DHYDRA_SDRAM_FMC=1 -DHYDRA_SDRAM_FMC_PINS=1"
#endif
#ifndef TEST_CASE
#error "build this test with -DTEST_CASE=1 (bank 1) or 2 (both banks)"
#endif

static int failures = 0;
#define CHECK(cond, msg) do { if (!(cond)) { printf("  FAIL: %s (line %d)\n", (msg), __LINE__); failures++; } } while (0)

FMC_Bank5_6_TypeDef stub_fmc56;
FMC_Bank1_TypeDef stub_fmc1;
volatile uint32_t stub_sdram1[STUB_SDRAM_WORDS];
volatile uint32_t stub_sdram2[STUB_SDRAM_WORDS];
GPIO_TypeDef stub_gpioa;
RCC_TypeDef stub_rcc;

#define MAX_INITS 16u
static struct { uintptr_t port; GPIO_InitTypeDef init; } inits[MAX_INITS];
static unsigned init_count;
static unsigned fmc_clock_calls;
static unsigned inits_before_fmc_clock;

void stub_clock_enable(int which)
{
    (void)which;
    fmc_clock_calls++;
    inits_before_fmc_clock = init_count;
}

void HAL_GPIO_Init(GPIO_TypeDef *port, GPIO_InitTypeDef *init)
{
    if (init_count < MAX_INITS) {
        inits[init_count].port = (uintptr_t)port;
        inits[init_count].init = *init;
    }
    init_count++;
}

#define PORT(index) ((uintptr_t)(GPIOA_BASE + (uintptr_t)(index) * (GPIOB_BASE - GPIOA_BASE)))

static const struct { unsigned port; uint32_t mask; } EXPECT[] = {
    {2u, 0x000Du}, {3u, 0xC703u}, {4u, 0xFF83u}, {5u, 0xF83Fu}, {6u, 0x8137u},
#if TEST_CASE == 1
    {7u, 0xFF00u},
#else
    {7u, 0xFFC0u},
#endif
    {8u, 0x06FFu},
};

int main(void)
{
    const unsigned want = (unsigned)(sizeof EXPECT / sizeof EXPECT[0]);
    uint32_t clocks = 0;

    CHECK(SdramFmc_Start() == SDRAM_OK, "the start-up returns 0 with the pins set up");
    CHECK(init_count == want && want == 7u, "one call per port of the plan, seven ports");
    for (unsigned i = 0; i < want && i < MAX_INITS; i++) {
        CHECK(inits[i].port == PORT(EXPECT[i].port), "the port is at its place in the bank of ports");
        CHECK(inits[i].init.Pin == EXPECT[i].mask, "the mask of the pins of the port");
        CHECK(inits[i].init.Mode == GPIO_MODE_AF_PP && inits[i].init.Pull == GPIO_NOPULL && inits[i].init.Speed == GPIO_SPEED_FREQ_VERY_HIGH, "alternate function, push-pull, no pull, fastest edge");
        CHECK(inits[i].init.Alternate == 12u, "alternate function 12, the FMC");
        clocks |= 1UL << EXPECT[i].port;
    }
    CHECK(stub_rcc.AHB4ENR == clocks, "the clock of every port of the plan is on, and of no other");
    CHECK(fmc_clock_calls == 1u && inits_before_fmc_clock == want, "all the pins are set up before the clock of the FMC is switched on");
    CHECK(SdramFmc_SetupPins() == 1 && init_count == 2u * want, "the pins can be set up again");

    if (failures == 0) printf("SDRAM_FMC_PINS=PASS case %d\n", TEST_CASE);
    return failures == 0 ? 0 : 1;
}
