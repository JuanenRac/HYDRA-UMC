/* =============================================================================
 * HYDRA-UMC Firmware - tests/test_cm7_bringup_start.c
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * Host test of the list of start-up stages of the CM7 (src/mcu_stm32h757/CM7/Cm7Bringup.c) with the clock set-up and the SDRAM driver built in, against the register blocks of
 * tests/stubs/h7bringup: everything ready, a crystal that does not become ready (fatal: the memory is not touched), a voltage scale that does not become ready (fatal, and the error
 * is the one of the voltage), a memory controller that stays busy (not fatal: the clock stage stays ok) and a missing report. Evidence: simulator.
 *
 *   cc -std=c11 -Wall -Wextra -DHYDRA_PLATFORM_H757 -DHYDRA_CM7_BRINGUP=1 -DHYDRA_RCC_CM7=1 -DHYDRA_SDRAM_FMC=1 -Itests/stubs/h7bringup -Isrc/mcu_stm32h757/CM7 \
 *      -Isrc/mcu_stm32h757/Common -o test_cm7_bringup_start tests/test_cm7_bringup_start.c src/mcu_stm32h757/CM7/Cm7Bringup.c \
 *      src/mcu_stm32h757/CM7/RccCm7.c src/mcu_stm32h757/CM7/SdramFmc.c
 */
#include <stdio.h>
#include <string.h>

#include "Cm7Bringup.h"
#include "RccCm7.h"
#include "SdramFmc.h"

#if !HYDRA_CM7_BRINGUP || !HYDRA_RCC_CM7 || !HYDRA_SDRAM_FMC
#error "this test is for the list of stages with its switch and the two units on: build it with -DHYDRA_CM7_BRINGUP=1 -DHYDRA_RCC_CM7=1 -DHYDRA_SDRAM_FMC=1"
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

static unsigned clock_calls;
void stub_clock_enable(int which) { (void)which; clock_calls++; }

#define BCR1_PRESET 0x000030D2UL

static void preset(uint32_t cr, int vos_ready, uint32_t sdsr)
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
    stub_fmc56.SDSR = sdsr;
    clock_calls = 0u;
}

#define ALL_READY (RCC_CR_HSERDY | RCC_CR_PLL1RDY | RCC_CR_PLL2RDY)

/* the other stages of the list (the two buses and the peripherals) are not built into this program: they are skipped, which is not a failure */
#define BUS_BITS (((1u << CM7B_STAGE_COUNT) - 1u) & ~((1u << CM7B_STAGE_CLOCK) | (1u << CM7B_STAGE_SDRAM)))

int main(void)
{
    Cm7BringupReport rep;

    preset(ALL_READY, 1, 0u);
    CHECK(Cm7Bringup_Start(&rep) == 0, "the start-up with everything ready succeeds");
    CHECK(rep.ok == ((1u << CM7B_STAGE_CLOCK) | (1u << CM7B_STAGE_SDRAM)) && rep.failed == 0u && rep.skipped == BUS_BITS && !rep.fatal, "both stages worked and the other stages were skipped");
    CHECK(clock_calls == 1u && (stub_fmc1.BTCR[0] & (1UL << 31)) != 0UL, "the memory controller was started after the clock");
    CHECK((stub_rcc.CFGR & 7UL) == RCC_CFGR_SW_PLL1, "the core clock was switched");

    preset(0UL, 1, 0u);
    CHECK(Cm7Bringup_Start(&rep) == 1, "a crystal that does not become ready is fatal");
    CHECK(rep.fatal == 1u && rep.failed == (1u << CM7B_STAGE_CLOCK) && rep.skipped == ((1u << CM7B_STAGE_SDRAM) | BUS_BITS) && rep.ok == 0u, "the clock failed and the rest was skipped");
    CHECK(rep.first_failed == CM7B_STAGE_CLOCK && rep.first_error == (int)RCC_ERR_HSE, "the error is the one of the crystal");
    CHECK(clock_calls == 0u && stub_fmc1.BTCR[0] == BCR1_PRESET && stub_fmc56.SDCR[0] == 0UL, "the memory controller was not touched");

    preset(ALL_READY, 0, 0u);
    CHECK(Cm7Bringup_Start(&rep) == 1, "a voltage scale that does not become ready is fatal");
    CHECK(rep.first_failed == CM7B_STAGE_CLOCK && rep.first_error == RCCM7_E_VOLTAGE, "the error is the one of the voltage");
    CHECK(stub_rcc.PLLCKSELR == 0UL && clock_calls == 0u, "no clock register and no memory register was written");

    preset(ALL_READY, 1, 1UL << 5);
    CHECK(Cm7Bringup_Start(&rep) == 0, "a memory controller that stays busy is not fatal");
    CHECK(rep.ok == (1u << CM7B_STAGE_CLOCK) && rep.failed == (1u << CM7B_STAGE_SDRAM) && !rep.fatal, "the clock worked and the memory failed");
    CHECK(rep.first_failed == CM7B_STAGE_SDRAM && rep.first_error == (int)SDRAM_ERR_BUSY_TIMEOUT, "the error is the one of the memory");

    CHECK(Cm7Bringup_Start(NULL) == -1, "a missing report is refused");

    if (failures) {
        printf("cm7_bringup_start: %d check(s) failed\n", failures);
        return 1;
    }
    printf("cm7_bringup_start host logic tests passed\n");
    return 0;
}
