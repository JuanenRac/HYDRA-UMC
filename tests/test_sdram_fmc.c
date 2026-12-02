/* =============================================================================
 * HYDRA-UMC Firmware - tests/test_sdram_fmc.c
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * Host test of the SDRAM driver of the CM7 (src/mcu_stm32h757/CM7/SdramFmc.c) against register blocks and memory windows that the test owns (tests/stubs/h7fmc): the clock and the
 * enable bit of the controller, the values of the four timing registers, of the last command and of the refresh rate (the macros of Common/sdram_init.h, that the golden plan of
 * tools/sdram_plan.py checks), a controller that stays busy (the start-up stops before the first command), and the memory test over the window of each bank (the right window is
 * written, the other is not, and a bank that is off, a window that does not fit, a window that is not a power of two and a missing report are refused without a write).
 * Evidence: simulator.
 *
 *   cc -std=c11 -Wall -Wextra -DHYDRA_PLATFORM_H757 -DHYDRA_SDRAM_FMC=1 -Itests/stubs/h7fmc -Isrc/mcu_stm32h757/CM7 -Isrc/mcu_stm32h757/Common \
 *      -o test_sdram_fmc tests/test_sdram_fmc.c src/mcu_stm32h757/CM7/SdramFmc.c
 */
#include <stdio.h>
#include <string.h>

#include "SdramFmc.h"

#if !HYDRA_SDRAM_FMC
#error "this test is for the SDRAM driver with its switch on: build it with -DHYDRA_SDRAM_FMC=1"
#endif

static int failures = 0;
#define CHECK(cond, msg) do { if (!(cond)) { printf("  FAIL: %s (line %d)\n", (msg), __LINE__); failures++; } } while (0)

FMC_Bank5_6_TypeDef stub_fmc56;
FMC_Bank1_TypeDef stub_fmc1;
volatile uint32_t stub_sdram1[STUB_SDRAM_WORDS];
volatile uint32_t stub_sdram2[STUB_SDRAM_WORDS];

static unsigned clock_calls;
void stub_clock_enable(int which) { (void)which; clock_calls++; }

static void reset(uint32_t sdsr)
{
    memset(&stub_fmc56, 0, sizeof stub_fmc56);
    memset(&stub_fmc1, 0, sizeof stub_fmc1);
    stub_fmc1.BTCR[0] = 0x000030D2UL;
    stub_fmc56.SDSR = sdsr;
    clock_calls = 0u;
    for (unsigned i = 0; i < STUB_SDRAM_WORDS; i++) { stub_sdram1[i] = 0xAAAAAAAAu; stub_sdram2[i] = 0xAAAAAAAAu; }
}

static int untouched(volatile uint32_t *window)
{
    for (unsigned i = 0; i < STUB_SDRAM_WORDS; i++) if (window[i] != 0xAAAAAAAAu) return 0;
    return 1;
}

static void test_start(void)
{
    reset(0u);
    CHECK(SdramFmc_Start() == SDRAM_OK, "the start-up of a controller that is never busy succeeds");
    CHECK(clock_calls == 1u, "the clock of the FMC is switched on once");
    CHECK(stub_fmc1.BTCR[0] == (0x000030D2UL | (1UL << 31)), "the controller is enabled and the other bits of BCR1 stay");
    CHECK(stub_fmc56.SDCR[0] == (uint32_t)SDRAM_SDCR_VALUE, "SDCR1");
    CHECK(stub_fmc56.SDTR[0] == (uint32_t)SDRAM_SDTR_VALUE, "SDTR1");
    CHECK(stub_fmc56.SDCR[1] == (uint32_t)(SDRAM_SDCR_VALUE & SDRAM_SDCR2_MASK), "SDCR2 takes only what bank 2 owns");
    CHECK(stub_fmc56.SDTR[1] == (uint32_t)(SDRAM_SDTR_VALUE & SDRAM_SDTR2_MASK), "SDTR2 takes only what bank 2 owns");
    CHECK(stub_fmc56.SDCMR == (uint32_t)SDRAM_SDCMR(SDRAM_MODE_LOAD_MODE, 1U, SDRAM_MODE_REGISTER_VALUE), "the last command is the load of the mode register");
    CHECK(stub_fmc56.SDRTR == (uint32_t)(SDRAM_REFRESH_COUNT << 1), "the refresh rate");
}

static void test_busy(void)
{
    reset(1UL << 5);
    CHECK(SdramFmc_Start() == SDRAM_ERR_BUSY_TIMEOUT, "a controller that stays busy stops the start-up");
    CHECK(stub_fmc56.SDCMR == 0u, "no command was written");
    CHECK(stub_fmc56.SDRTR == 0u, "the refresh rate was not written");
    CHECK(stub_fmc56.SDCR[0] == (uint32_t)SDRAM_SDCR_VALUE, "the timing registers were written before the first command");
}

static void test_memory(void)
{
    MemtestReport report;
    memset(&report, 0xFF, sizeof report);
    reset(0u);
    CHECK(SdramFmc_Test(1u, 1024u, &report) == MEMTEST_OK && report.status == MEMTEST_OK, "a window of bank 1 passes on a plain memory");
    CHECK(untouched(stub_sdram2), "bank 2 is not written by a test of bank 1");
    CHECK(stub_sdram1[0] == 0u && stub_sdram1[1023] == 0u, "the window of bank 1 was written (the march ends on zeros)");
    CHECK(stub_sdram1[1024] == 0xAAAAAAAAu, "the word after the window was not written");

    reset(0u);
    CHECK(SdramFmc_Test(1u, 1000u, &report) == MEMTEST_BAD_WINDOW && report.status == MEMTEST_BAD_WINDOW, "a window that is not a power of two is refused");
    CHECK(untouched(stub_sdram1), "and nothing is written");
    CHECK(SdramFmc_Test(1u, 0u, &report) == MEMTEST_BAD_WINDOW, "a window of no words is refused");
    CHECK(SdramFmc_Test(1u, 67108864u, &report) == MEMTEST_BAD_WINDOW, "a window larger than bank 1 is refused");
    CHECK(SdramFmc_Test(0u, 1024u, &report) == MEMTEST_BAD_WINDOW, "a bank 0 does not exist");
    CHECK(SdramFmc_Test(3u, 1024u, &report) == MEMTEST_BAD_WINDOW, "a bank 3 does not exist");
    CHECK(SdramFmc_Test(1u, 1024u, NULL) == MEMTEST_BAD_WINDOW, "a missing report is refused");
    CHECK(untouched(stub_sdram1) && untouched(stub_sdram2), "none of the refused requests wrote a word");
#if HYDRA_SDRAM_BANK2_ENABLED
    CHECK(SdramFmc_Test(2u, 1024u, &report) == MEMTEST_OK, "bank 2 is tested when the build enables it");
    CHECK(stub_sdram2[0] == 0u && untouched(stub_sdram1), "and only its own window is written");
#else
    CHECK(SdramFmc_Test(2u, 1024u, &report) == MEMTEST_BAD_WINDOW, "a bank that the build does not enable is refused");
    CHECK(untouched(stub_sdram2), "and its window is not written");
#endif
}

int main(void)
{
    test_start();
    test_busy();
    test_memory();
    if (failures) {
        printf("sdram_fmc: %d check(s) failed\n", failures);
        return 1;
    }
    printf("sdram_fmc host logic tests passed\n");
    return 0;
}
