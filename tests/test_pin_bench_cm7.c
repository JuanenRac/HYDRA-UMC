/* =============================================================================
 * HYDRA-UMC Firmware - tests/test_pin_bench_cm7.c
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * Host test of the cycle counter and of the call of the PIN bench of the CM7 (src/mcu_stm32h757/CM7/PinBenchCm7.c) against plain structures (tests/stubs/h7dwt): the start switches the trace
 * unit on, unlocks the counter with the key of the lock access register, starts it from zero and enables it; the read gives the counter as it is; the bench runs the real PBKDF2
 * (src/ui_h757/core/ui_pin.c) for the iterations asked for, or for those of config/pin_hash.cfg when none is, and returns the cycles that passed between the two reads of the counter (here a
 * counter that does not move, so none). The arithmetic of the harness with a counter that does move is tested in src/ui_h757/test/ui_pin_test.c. Evidence: simulator.
 *
 *   cc -std=c11 -Wall -Wextra -Werror -DHYDRA_PIN_BENCH_CM7=1 -Itests/stubs/h7dwt -Isrc/mcu_stm32h757/CM7 -Isrc/mcu_stm32h757/Common -Isrc/ui_h757/core \
 *      -o test_pin_bench_cm7 tests/test_pin_bench_cm7.c src/mcu_stm32h757/CM7/PinBenchCm7.c src/ui_h757/core/ui_pin.c
 */
#include <stdio.h>
#include <string.h>

#include "stm32h7xx_hal.h"
#include "PinBenchCm7.h"

#if !HYDRA_PIN_BENCH_CM7
#error "this test is for the bench with its switch on: build it with -DHYDRA_PIN_BENCH_CM7=1"
#endif

static int failures = 0;
#define CHECK(cond, msg) do { if (!(cond)) { printf("  FAIL: %s (line %d)\n", (msg), __LINE__); failures++; } } while (0)

DWT_Type stub_dwt;
CoreDebug_Type stub_coredebug;

static const uint8_t WANT3[32] = {0x8a, 0x95, 0xfb, 0x7e, 0x0e, 0x89, 0xe4, 0x08, 0x2d, 0x40, 0x7c, 0x2d, 0x20, 0x7a, 0x85, 0x9d, 0x90, 0x8e, 0xdd, 0x6e, 0x06, 0xd0, 0x86, 0xb1, 0x5f, 0x5f, 0x24, 0x5b, 0xee, 0x67, 0x11, 0x1b};
static const uint8_t WANT1000[32] = {0x67, 0xa2, 0x4e, 0xcb, 0xc3, 0xe3, 0x85, 0x14, 0xe6, 0x49, 0xe7, 0x5e, 0x48, 0x7b, 0x67, 0xec, 0x7c, 0x4f, 0x87, 0x9d, 0x90, 0x8f, 0x59, 0x5c, 0x0c, 0x66, 0x23, 0xd4, 0xf7, 0x3b, 0xf5, 0xc5};

int main(void)
{
    uint8_t out[32];

    stub_dwt.CYCCNT = 0xDEADBEEFUL;
    DwtCycles_Enable();
    CHECK((stub_coredebug.DEMCR & CoreDebug_DEMCR_TRCENA_Msk) != 0UL, "the trace unit is on");
    CHECK(stub_dwt.LAR == 0xC5ACCE55UL, "the counter is unlocked with the key");
    CHECK(stub_dwt.CYCCNT == 0UL, "the counter starts from zero");
    CHECK((stub_dwt.CTRL & DWT_CTRL_CYCCNTENA_Msk) != 0UL, "the counter is enabled");

    stub_dwt.CYCCNT = 0x12345678UL;
    CHECK(DwtCycles_Read(0) == 0x12345678UL, "the read gives the counter as it is");

    memset(out, 0, sizeof out);
    CHECK(PinBenchCm7_Run(3u, out) == 0u, "a counter that does not move: no cycles");
    CHECK(memcmp(out, WANT3, 32) == 0, "the bench runs the real PBKDF2 for the iterations asked for");
    CHECK(stub_dwt.CYCCNT == 0UL, "the bench starts the counter from zero");

    memset(out, 0, sizeof out);
    CHECK(PinBenchCm7_Run(0u, out) == 0u && memcmp(out, WANT1000, 32) == 0, "iterations 0: the 1000 of config/pin_hash.cfg");

    if (failures == 0) printf("PIN_BENCH_CM7=PASS\n");
    return failures == 0 ? 0 : 1;
}
