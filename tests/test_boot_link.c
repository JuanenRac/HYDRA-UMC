/* =============================================================================
 * HYDRA-UMC Firmware - tests/test_boot_link.c
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * The set-up faults and the held outgoing reply of the CM4 bootloader. */
#include <stdio.h>
#include <string.h>

#include "boot_link.h"

static int failures;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); failures++; } } while (0)

int main(void)
{
    CHECK(BootLink_CanUpdate(0u));
    CHECK(BootLink_CanUpdate(BOOT_FAULT_CAN_INIT)); /* a stack bus that did not start still leaves the SPI update */
    CHECK(BootLink_CanUpdate(BOOT_FAULT_CAN_FILTER | BOOT_FAULT_CAN_START | BOOT_FAULT_CLOCK));
    CHECK(!BootLink_CanUpdate(BOOT_FAULT_SPI_INIT));

    /* the order of the main loop of the bootloader: a transaction completes, its frame is dispatched, then an own frame is loaded if the slot is free */
    BootTxSlot_t slot = {0};
    const char *pending = "heartbeat"; /* stashed at the end of the pass before */
    const char *wire = "idle";
    BootTxSlot_Delivered(&slot);
    wire = "page ack of a board"; BootTxSlot_Filled(&slot);   /* the relayed reply */
    if (BootTxSlot_Free(&slot) && pending) { wire = pending; pending = 0; BootTxSlot_Filled(&slot); }
    CHECK(strcmp(wire, "page ack of a board") == 0);
    CHECK(pending != 0); /* the heartbeat waits for its turn */

    /* a transaction the master did not clock: the reply stays */
    if (BootTxSlot_Free(&slot) && pending) { wire = pending; pending = 0; BootTxSlot_Filled(&slot); }
    CHECK(strcmp(wire, "page ack of a board") == 0);

    BootTxSlot_Delivered(&slot);
    if (BootTxSlot_Free(&slot) && pending) { wire = pending; pending = 0; BootTxSlot_Filled(&slot); }
    CHECK(strcmp(wire, "heartbeat") == 0);

    if (failures == 0) printf("boot_link host logic tests passed\n");
    return failures != 0;
}
