/* =============================================================================
 * HYDRA-UMC Firmware - tests/test_pin_hash_cfg.c
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * Host test of the numbers of the hash peripheral behind the PIN check (src/mcu_stm32h757/Common/pin_hash_cfg.h): the starting values are valid, and a limit of polls or a number of bench
 * iterations outside its range is refused at both ends. Evidence: simulator.
 *
 *   cc -std=c11 -Wall -Wextra -Werror -Isrc/mcu_stm32h757/Common -o test_pin_hash_cfg tests/test_pin_hash_cfg.c
 */
#include <stdio.h>

#include "pin_hash_cfg.h"

static int failures = 0;
#define CHECK(cond, msg) do { if (!(cond)) { printf("  FAIL: %s (line %d)\n", (msg), __LINE__); failures++; } } while (0)

int main(void)
{
    PinHashCfg c, d;

    PinHashCfg_Defaults(&c);
    CHECK(c.spin_limit == PHC_SPIN_LIMIT && c.bench_iterations == PHC_BENCH_ITERATIONS, "defaults");
    CHECK(PinHashCfg_Valid(&c), "the starting values are valid");
    CHECK(!PinHashCfg_Valid(0), "null");

    d = c;
    d.spin_limit = 0;
    CHECK(!PinHashCfg_Valid(&d), "no polls at all");
    d.spin_limit = 1;
    CHECK(PinHashCfg_Valid(&d), "one poll");
    d.spin_limit = PHC_SPIN_LIMIT_MAX;
    CHECK(PinHashCfg_Valid(&d), "the most polls");
    d.spin_limit = PHC_SPIN_LIMIT_MAX + 1U;
    CHECK(!PinHashCfg_Valid(&d), "too many polls");

    d = c;
    d.bench_iterations = 0;
    CHECK(!PinHashCfg_Valid(&d), "no iterations");
    d.bench_iterations = 1;
    CHECK(PinHashCfg_Valid(&d), "one iteration");
    d.bench_iterations = PHC_BENCH_ITERATIONS_MAX;
    CHECK(PinHashCfg_Valid(&d), "the most iterations");
    d.bench_iterations = PHC_BENCH_ITERATIONS_MAX + 1U;
    CHECK(!PinHashCfg_Valid(&d), "too many iterations");

    if (failures == 0) printf("PIN_HASH_CFG=PASS\n");
    return failures == 0 ? 0 : 1;
}
