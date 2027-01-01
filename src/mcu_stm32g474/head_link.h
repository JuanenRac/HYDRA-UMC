/* =============================================================================
 * HYDRA-UMC Firmware - src/mcu_stm32g474/head_link.h
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * head_link.h - what the Robot Controller Board owes its tool head on FDCAN2 (HAL-free, host-testable): a stop that could not go out, or one that may have been lost because the link
 * fell to bus-off, is offered again until the controller of the link takes it. The board latches itself on a bus-off of this link as it does on the one of the stack bus, so the stop
 * that is owed is always that of a latched board; once the board is released nothing is owed. tests/test_head_link.c. Evidence: simulator; not run on a board.
 * ============================================================================= */
#ifndef HYDRA_UMC_HEAD_LINK_H
#define HYDRA_UMC_HEAD_LINK_H

#include <stdint.h>

typedef struct {
    uint8_t stop_owed;
    uint8_t off;        /* the link was in bus-off at the last pass */
    uint32_t bus_offs;  /* how many times it fell */
} HeadLink_t;

/* A stop frame was offered to the link: `taken` 0 means it did not go out. */
static inline void HeadLink_OnStopOffered(HeadLink_t *h, uint8_t taken)
{
    h->stop_owed = (uint8_t)(!taken);
}

/* Once per pass with the state of the link. Returns 1 when the link has just fallen: the caller latches the board. The stop is then owed. */
static inline uint8_t HeadLink_Pass(HeadLink_t *h, uint8_t bus_off)
{
    uint8_t fell = (uint8_t)(bus_off && !h->off);
    h->off = (uint8_t)(bus_off != 0u);
    if (fell) h->bus_offs++;
    if (bus_off) h->stop_owed = 1u;
    return fell;
}

/* 1 when the owed stop is to be offered now: the link is up and the board is still latched. A released board owes nothing. */
static inline uint8_t HeadLink_StopDue(HeadLink_t *h, uint8_t latched)
{
    if (!latched) h->stop_owed = 0u;
    return (uint8_t)(h->stop_owed && !h->off);
}

#endif /* HYDRA_UMC_HEAD_LINK_H */
