/* =============================================================================
 * HYDRA-UMC Firmware - tests/test_fmc_pins.c
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * Host test of the pins of the FMC towards the SDRAM (src/mcu_stm32h757/Common/fmc_pins.h): the starting values can be used together, a table with a pin named twice or a port outside the
 * chip is refused, and the plan gives the right mask on every port for a bus of 32 bits with bank 1 fitted, with both banks and with a bus of 16 bits, and nothing for a width that does
 * not exist. The expected masks are written here from the signals of the chip, not computed by the code under test. Evidence: simulator.
 *
 *   cc -std=c11 -Wall -Wextra -Werror -Isrc/mcu_stm32h757/Common -o test_fmc_pins tests/test_fmc_pins.c
 */
#include <stdio.h>

#include "fmc_pins.h"

static int failures = 0;
#define CHECK(cond, msg) do { if (!(cond)) { printf("  FAIL: %s (line %d)\n", (msg), __LINE__); failures++; } } while (0)

/* port index (C is 2 ... I is 8) and the mask of its pins */
static const FmcPortMask EXPECT_32_BANK1[] = {{2U, 0x000DU}, {3U, 0xC703U}, {4U, 0xFF83U}, {5U, 0xF83FU}, {6U, 0x8137U}, {7U, 0xFF00U}, {8U, 0x06FFU}};
static const FmcPortMask EXPECT_32_BOTH[] = {{2U, 0x000DU}, {3U, 0xC703U}, {4U, 0xFF83U}, {5U, 0xF83FU}, {6U, 0x8137U}, {7U, 0xFFC0U}, {8U, 0x06FFU}};
static const FmcPortMask EXPECT_16_BANK1[] = {{2U, 0x000DU}, {3U, 0xC703U}, {4U, 0xFF83U}, {5U, 0xF83FU}, {6U, 0x8137U}};

static int plan_is(uint32_t bits, int bank1, int bank2, const FmcPortMask *want, uint32_t want_count)
{
    FmcPortMask out[FMCP_PORT_COUNT];
    const uint32_t n = FmcPins_Plan(bits, bank1, bank2, out);
    if (n != want_count) return 0;
    for (uint32_t i = 0; i < n; i++) {
        if (out[i].port != want[i].port || out[i].mask != want[i].mask) return 0;
    }
    return 1;
}

int main(void)
{
    FmcPortMask out[FMCP_PORT_COUNT];
    uint8_t table[3];

    CHECK(FMCP_ALTERNATE == 12U && FMCP_PORT_COUNT == 11U, "the alternate function of the FMC and the ports of the chip");
    CHECK(sizeof FMCP_DATA == 32U && sizeof FMCP_ADDRESS == 13U && sizeof FMCP_BANK_ADDRESS == 2U && sizeof FMCP_BYTE_LANES == 4U && sizeof FMCP_CONTROL == 4U, "the sizes of the groups");
    CHECK(sizeof FMCP_BANK1 == 2U && sizeof FMCP_BANK2 == 2U, "two pins per bank");
    CHECK(FMCP_DATA[0] == FMCP_PIN(3U, 14U) && FMCP_DATA[16] == FMCP_PIN(7U, 8U) && FMCP_DATA[31] == FMCP_PIN(8U, 10U), "D0 is PD14, D16 is PH8, D31 is PI10");
    CHECK(FMCP_CONTROL[3] == FMCP_PIN(2U, 0U) && FMCP_BANK1[0] == FMCP_PIN(2U, 2U) && FMCP_BANK2[1] == FMCP_PIN(7U, 7U), "SDNWE is PC0, bank 1 chip select PC2, bank 2 clock enable PH7");
    CHECK(FmcPins_Valid(), "the starting values can be used together");

    table[0] = FMCP_PIN(3U, 14U);
    table[1] = FMCP_PIN(4U, 7U);
    table[2] = FMCP_PIN(3U, 14U);
    CHECK(FmcPins_TableValid(table, 2U), "two different pins");
    CHECK(!FmcPins_TableValid(table, 3U), "a pin named twice");
    table[2] = FMCP_PIN(10U, 15U);
    CHECK(FmcPins_TableValid(table, 3U), "the last pin of the last port");
    table[2] = (uint8_t)(11U << 4);
    CHECK(!FmcPins_TableValid(table, 3U), "a port outside the chip");
    CHECK(!FmcPins_TableValid(0, 0U), "no table");
    CHECK(FmcPins_TableValid(table, 0U), "an empty table has nothing wrong");

    CHECK(plan_is(32U, 1, 0, EXPECT_32_BANK1, 7U), "32 bits, bank 1: seven ports with the masks of the signals");
    CHECK(plan_is(32U, 1, 1, EXPECT_32_BOTH, 7U), "32 bits, both banks: bank 2 adds PH6 and PH7");
    CHECK(plan_is(16U, 1, 0, EXPECT_16_BANK1, 5U), "16 bits, bank 1: no pin of the upper half, no port H or I");
    CHECK(FmcPins_Plan(8U, 1, 0, out) == 0U && FmcPins_Plan(0U, 1, 0, out) == 0U && FmcPins_Plan(64U, 1, 0, out) == 0U, "a width that is not 16 or 32 gives no plan");
    CHECK(FmcPins_Plan(32U, 0, 1, out) == 7U && out[5].port == 7U && out[5].mask == 0xFFC0U, "bank 2 alone: its two pins are on port H");
    CHECK(FmcPins_Plan(32U, 0, 0, out) == 7U && out[5].mask == 0xFF00U, "no bank: the shared pins only");

    if (failures == 0) printf("FMC_PINS=PASS\n");
    return failures == 0 ? 0 : 1;
}
