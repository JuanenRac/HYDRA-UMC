/* =============================================================================
 * HYDRA-UMC - boot_link.h
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * ============================================================================= */
/* The set-up faults of the CM4 bootloader and the outgoing SPI frame. No HAL: tests/test_boot_link.c runs it on the host. */
#ifndef HYDRA_UMC_BOOT_LINK_H
#define HYDRA_UMC_BOOT_LINK_H

#include <stdint.h>

#define BOOT_FAULT_CLOCK        0x01u
#define BOOT_FAULT_CAN_INIT     0x02u
#define BOOT_FAULT_CAN_FILTER   0x04u
#define BOOT_FAULT_CAN_START    0x08u
#define BOOT_FAULT_SPI_INIT     0x10u
#define BOOT_FAULT_LINK_MASK    (BOOT_FAULT_CAN_INIT | BOOT_FAULT_CAN_FILTER | BOOT_FAULT_CAN_START | BOOT_FAULT_SPI_INIT)

/* An update of this core comes in over SPI only, so a stack bus that did not start never closes the door to it. */
static inline uint8_t BootLink_CanUpdate(uint32_t faults)
{
    return (uint8_t)((faults & BOOT_FAULT_SPI_INIT) == 0u);
}

/* The outgoing frame holds one reply until the master has clocked it out. `held` is 1 from the moment a reply is written into the frame until the next transaction that
 * completes; while it is 1 no own frame (a heartbeat, a status) is written over it. */
typedef struct { uint8_t held; } BootTxSlot_t;

static inline void BootTxSlot_Delivered(BootTxSlot_t *slot) { slot->held = 0u; }
static inline void BootTxSlot_Filled(BootTxSlot_t *slot) { slot->held = 1u; }
static inline uint8_t BootTxSlot_Free(const BootTxSlot_t *slot) { return (uint8_t)(slot->held == 0u); }

#endif /* HYDRA_UMC_BOOT_LINK_H */
