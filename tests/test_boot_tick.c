/* =============================================================================
 * HYDRA-UMC Firmware - tests/test_boot_tick.c
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * Host test of the millisecond counter of the start-up of the CM7 (src/mcu_stm32h757/Common/boot_tick.h): it advances from the cycle counter alone, so a wait of the start-up ends with
 * interrupts disabled; the wrap of the counter and the change of the core clock are followed. Evidence: simulator.
 *
 *   cc -std=c11 -Wall -Wextra -Werror -Isrc/mcu_stm32h757/Common -o test_boot_tick tests/test_boot_tick.c
 */
#include <stdio.h>

#include "boot_tick.h"

static int failures = 0;
#define CHECK(cond, msg) do { if (!(cond)) { printf("  FAIL: %s (line %d)\n", (msg), __LINE__); failures++; } } while (0)

int main(void)
{
    BootTick t;
    uint32_t cycles = 0xFFFF0000UL, now = 0U, reads;

    BootTick_Start(&t, cycles);
    CHECK(BootTick_Now(&t, cycles, 64000000UL) == 0U, "it starts at 0");
    CHECK(BootTick_Now(&t, cycles + 63999U, 64000000UL) == 0U, "a millisecond is not over one cycle early");
    CHECK(BootTick_Now(&t, cycles + 64000U, 64000000UL) == 1U, "it is at its last cycle, across the wrap of the counter or not");

    /* a wait of 100 ms, as HAL_Delay does it: reads of odd sizes, no interrupt anywhere */
    BootTick_Start(&t, cycles);
    for (reads = 0U; now < 100U && reads < 100000U; reads++) {
        cycles += 12345U;
        now = BootTick_Now(&t, cycles, 64000000UL);
    }
    CHECK(now == 100U, "a time-out of 100 ms expires");
    CHECK(reads >= 518U && reads <= 520U, "after 100 ms of cycles, the remainders kept");

    /* the clock tree goes up in the middle of the start-up */
    CHECK(BootTick_Now(&t, cycles + 4800000U, 480000000UL) == 110U, "10 ms at the new clock");
    CHECK(BootTick_Now(&t, cycles + 4800000U + 480000U, 480000000UL) == 111U, "and one more");
    CHECK(BootTick_Now(&t, cycles + 9999999U, 999UL) == 111U, "a clock under 1 kHz moves nothing");

    if (failures != 0) {
        printf("boot_tick: %d check(s) failed\n", failures);
        return 1;
    }
    printf("boot_tick host logic tests passed\n");
    return 0;
}
