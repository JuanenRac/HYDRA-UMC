/* =============================================================================
 * HYDRA-UMC Firmware - tests/test_hash_cm7.c
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * Host test of the registers behind the hash peripheral of the CM7 (src/mcu_stm32h757/CM7/HashCm7.c) against plain structures (tests/stubs/h7hash) that the test owns. The sequence itself
 * is tested against a model of the peripheral in tests/test_hash_hmac.c; here the driver is checked to put the real registers behind it: the clock of the peripheral is switched on by the
 * start and not before, a call before the start (or after a start that was refused) answers "do it in software" without touching a register, the control, data and string registers hold the
 * last values of the sequence, the digest comes from the block HASH_DIGEST and a peripheral that stays busy gives a time-out that is also "do it in software". Two cases (picked by
 * -DTEST_CASE): 1 the starting values; 2 a set of numbers that cannot work (a limit of zero polls): nothing is touched. Evidence: simulator.
 *
 *   cc -std=c11 -Wall -Wextra -Werror -DHYDRA_PIN_HASH_CM7=1 -DTEST_CASE=1 -Itests/stubs/h7hash -Isrc/mcu_stm32h757/CM7 -Isrc/mcu_stm32h757/Common \
 *      -o test_hash_cm7 tests/test_hash_cm7.c src/mcu_stm32h757/CM7/HashCm7.c
 */
#include <stdio.h>
#include <string.h>

#include "stm32h7xx_hal.h"
#include "HashCm7.h"
#include "hash_hmac.h"

#if !HYDRA_PIN_HASH_CM7
#error "this test is for the driver with its switch on: build it with -DHYDRA_PIN_HASH_CM7=1"
#endif
#ifndef TEST_CASE
#error "build this test with -DTEST_CASE=1 or 2"
#endif

static int failures = 0;
#define CHECK(cond, msg) do { if (!(cond)) { printf("  FAIL: %s (line %d)\n", (msg), __LINE__); failures++; } } while (0)

RCC_TypeDef stub_rcc;
HASH_TypeDef stub_hash;
HASH_DIGEST_TypeDef stub_digest;

int main(void)
{
    uint8_t out[32];
    const uint8_t key[4] = {'4', '8', '2', '1'};
    uint8_t message[20];

    memset(out, 0xEE, sizeof out);
    memset(message, 0x11, sizeof message);

#if TEST_CASE == 1
    CHECK(ui_pin_hw_hmac_sha256(key, sizeof key, message, sizeof message, out) == 1, "before the start: do it in software");
    CHECK(stub_hash.CR == 0UL && stub_hash.DIN == 0UL && stub_hash.STR == 0UL && out[0] == 0xEEu, "before the start: no register touched, the output untouched");

    CHECK(HashCm7_Init() == 1, "the starting values open");
    CHECK((stub_rcc.AHB2ENR & (1UL << 5)) != 0UL, "the clock of the hash peripheral is on");

    for (uint32_t i = 0; i < 8u; i++) stub_digest.HR[i] = 0x11223344UL + i * 0x01010101UL;
    stub_hash.SR = HASH_SR_DCIS; /* not busy, digest complete: every wait passes at once */
    CHECK(ui_pin_hw_hmac_sha256(key, sizeof key, message, sizeof message, out) == 0, "the peripheral answers");
    CHECK(stub_hash.CR == (HASH_CR_ALGO_SHA256 | HASH_CR_MODE_HMAC | HASH_CR_DATATYPE_BYTES | HASH_CR_INIT), "the control word of the HMAC mode");
    CHECK(stub_hash.DIN == 0x31323834UL, "the last data word is the key again, '4' in the lowest byte");
    CHECK(stub_hash.STR == HASH_STR_DCAL, "the last string word: DCAL, all four bytes of the last word valid");
    CHECK(out[0] == 0x11u && out[1] == 0x22u && out[2] == 0x33u && out[3] == 0x44u && out[4] == 0x12u && out[31] == 0x4Bu, "the digest comes from the digest block, big-endian");

    stub_hash.SR = HASH_SR_BUSY; /* busy for ever: the wait gives up */
    memset(out, 0xEE, sizeof out);
    CHECK(ui_pin_hw_hmac_sha256(key, sizeof key, message, sizeof message, out) == 1 && out[0] == 0xEEu, "a peripheral that stays busy: do it in software, the output untouched");
    CHECK(ui_pin_hw_hmac_sha256(key, 0u, message, sizeof message, out) == 1, "a bad argument: do it in software");
#else
    CHECK(HashCm7_Init() == 0, "a set of numbers that cannot work is refused");
    CHECK(stub_rcc.AHB2ENR == 0UL, "the clock was not touched");
    CHECK(ui_pin_hw_hmac_sha256(key, sizeof key, message, sizeof message, out) == 1 && out[0] == 0xEEu, "after a refusal: do it in software");
#endif

    if (failures == 0) printf("HASH_CM7=PASS case %d\n", TEST_CASE);
    return failures == 0 ? 0 : 1;
}
