/* =============================================================================
 * HYDRA-UMC Firmware - tests/test_flash_wait.c
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * Host test of the table of flash wait states (src/mcu_stm32h757/Common/flash_wait.h) with the bus clocks the two cores set up. Evidence: simulator.
 *
 *   cc -std=c11 -Wall -Wextra -Werror -Isrc/mcu_stm32h757/Common -o test_flash_wait tests/test_flash_wait.c
 */
#include <stdio.h>

#include "flash_wait.h"

static int failures = 0;
#define CHECK(cond, msg) do { if (!(cond)) { printf("  FAIL: %s (line %d)\n", (msg), __LINE__); failures++; } } while (0)

int main(void)
{
    static const struct { uint32_t hclk; uint8_t scale0; uint32_t states; } table[] = {
        {64000000UL, 0u, 0u}, {70000000UL, 1u, 0u}, {70000001UL, 0u, 1u}, {140000000UL, 1u, 1u}, {140000001UL, 0u, 2u},
        {200000000UL, 0u, 2u}, /* the CM7 tree, scale 1 */
        {210000000UL, 1u, 2u}, {210000001UL, 0u, 3u},
        {240000000UL, 1u, 4u}, /* the CM4 tree at 480 MHz, scale 0 */
    };
    for (unsigned i = 0; i < sizeof table / sizeof table[0]; i++) CHECK(FlashWait_States(table[i].hclk, table[i].scale0) == table[i].states, "the wait states of the table");

    if (failures != 0) {
        printf("flash_wait: %d check(s) failed\n", failures);
        return 1;
    }
    printf("flash_wait host logic tests passed\n");
    return 0;
}
