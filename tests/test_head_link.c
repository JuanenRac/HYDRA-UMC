/* =============================================================================
 * HYDRA-UMC Firmware - tests/test_head_link.c
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * Host test of the stop owed to the tool head (src/mcu_stm32g474/head_link.h) with the decision of the stop node (estop_can.h): a bus-off of the link latches the board, is counted, and
 * the stop reaches the head once the link is back; a stop that did not go out is offered again; a released board owes nothing. Evidence: simulator.
 *
 *   cc -std=c11 -Wall -Wextra -Werror -Isrc/mcu_stm32g474 -o test_head_link tests/test_head_link.c
 */
#include <stdio.h>

#include "head_link.h"

static int failures = 0;
#define CHECK(cond, msg) do { if (!(cond)) { printf("  FAIL: %s (line %d)\n", (msg), __LINE__); failures++; } } while (0)

int main(void)
{
    HeadLink_t h = {0u, 0u, 0UL};

    CHECK(HeadLink_Pass(&h, 0u) == 0u && HeadLink_StopDue(&h, 1u) == 0u, "a link that works owes nothing");
    CHECK(HeadLink_Pass(&h, 1u) == 1u && h.bus_offs == 1UL, "a fall is reported once and counted");
    CHECK(HeadLink_Pass(&h, 1u) == 0u && h.bus_offs == 1UL, "staying down is not another fall");
    CHECK(HeadLink_StopDue(&h, 1u) == 0u, "nothing is offered to a link that is down");
    CHECK(HeadLink_Pass(&h, 0u) == 0u && HeadLink_StopDue(&h, 1u) == 1u, "once it is back the stop is due");
    HeadLink_OnStopOffered(&h, 0u);
    CHECK(HeadLink_StopDue(&h, 1u) == 1u, "a stop that did not go out is offered again");
    HeadLink_OnStopOffered(&h, 1u);
    CHECK(HeadLink_StopDue(&h, 1u) == 0u, "one that went out is not");
    HeadLink_OnStopOffered(&h, 0u);
    CHECK(HeadLink_StopDue(&h, 0u) == 0u && HeadLink_StopDue(&h, 1u) == 0u, "a released board owes nothing");
    CHECK(HeadLink_Pass(&h, 1u) == 1u && h.bus_offs == 2UL, "a second fall is counted");

    if (failures != 0) {
        printf("head_link: %d check(s) failed\n", failures);
        return 1;
    }
    printf("head_link host logic tests passed\n");
    return 0;
}
