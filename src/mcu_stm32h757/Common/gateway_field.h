/* =============================================================================
 * HYDRA-UMC Firmware - src/mcu_stm32h757/Common/gateway_field.h
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * gateway_field.h - the `field` callback of the gateway of the CM7 (gateway_dispatch.h, tier GW_TARGET_FIELD), over FDCAN2, the bus of the tool head (HAL-free, host-testable). It is
 * the downlink that the relay of the controller board of the G474 gives (RobotControllerRelay.c): a frame of the host goes out on the field bus and the answer comes back to the host.
 * The identifier of the frame is the 11 bits  slot << 8 | type  of the request (slot 0 to 7 are the high bits of the identifier, the type byte its low 8 bits); the first frame that
 * comes back in the same window of 64 identifiers is the answer. The rules are those of the relay of the G474:
 *   - an identifier above 0x7FF does not exist and is refused;
 *   - the stop family, identifiers 0x000 to 0x004 (the stop frame and its heartbeat 0x001, the announcement of the silence of the brain 0x002, the reserved 0x003 and the frame of
 *     the safety zones 0x004), is NEVER put on the bus from here: the stop travels on the bus on its own and the gateway is not a way to make it up. A frame of that family that
 *     comes in while the gateway waits is dropped as well, never handed to the host as an answer;
 *   - a frame of another window is dropped and the wait goes on; when the time is over, or the frame could not be queued, the callback returns 0 and the gateway answers STATUS_ERROR.
 * The bus is reached only through GatewayCanOps (gateway_stack_a.h: the HAL on the board, a double in the tests). Fail closed: with no bus bound the tier is not routed. Nothing
 * here has run on a board.
 * ============================================================================= */
#ifndef HYDRA_UMC_GATEWAY_FIELD_H
#define HYDRA_UMC_GATEWAY_FIELD_H

#include <stdint.h>
#include <string.h>

#include "gateway_dispatch.h"
#include "gateway_stack_a.h"

#define GFD_ID_MAX 0x7FFUL
#define GFD_SLOT_MAX 7u            /* the high 3 bits of the identifier */
#define GFD_WINDOW 0x40UL
#define GFD_STOP_FAMILY_MAX 0x004UL /* identifiers 0x000 to this one are never sent and never taken as an answer */
#define GFD_TIMEOUT_MIN_MS 1u
#define GFD_TIMEOUT_MAX_MS 1000u

typedef struct {
    uint32_t sent, refused, stop_refused, answered, timeouts, tx_failed, foreign_dropped, stop_dropped;
} GatewayFieldCounters;

typedef struct {
    GatewayCanOps ops;
    void *can_ctx;
    uint32_t timeout_ms;
    GatewayFieldCounters counters;
} GatewayField_t;

/* Returns 0 when a callback is missing or the time-out is outside 1..1000 ms. */
static inline int GatewayField_Init(GatewayField_t *f, const GatewayCanOps *ops, void *can_ctx, uint32_t timeout_ms)
{
    if (!ops || !ops->tx || !ops->rx || !ops->now_ms || timeout_ms < GFD_TIMEOUT_MIN_MS || timeout_ms > GFD_TIMEOUT_MAX_MS) return 0;
    memset(f, 0, sizeof *f);
    f->ops = *ops;
    f->can_ctx = can_ctx;
    f->timeout_ms = timeout_ms;
    return 1;
}

/* The `field` callback of GatewayOps: `ctx` is the GatewayField_t. Returns 1 with the reply filled, 0 when there is no answer. */
static inline int GatewayField_Exchange(void *ctx, uint8_t slot, uint8_t type, const uint8_t *payload, uint8_t dlc, GatewayReply *reply)
{
    GatewayField_t *f = (GatewayField_t *)ctx;
    if (slot > GFD_SLOT_MAX) {
        f->counters.refused++;
        return 0;
    }
    const uint32_t id = ((uint32_t)slot << 8) | type;
    if (id <= GFD_STOP_FAMILY_MAX) {
        f->counters.stop_refused++;
        return 0;
    }
    uint8_t data[8] = {0};
    const uint8_t length = dlc > 8u ? 8u : dlc;
    if (length) memcpy(data, payload, length);
    if (!f->ops.tx(f->can_ctx, id, data, length)) {
        f->counters.tx_failed++;
        return 0;
    }
    f->counters.sent++;
    const uint32_t base = id & ~(GFD_WINDOW - 1UL);
    const uint32_t start = f->ops.now_ms(f->can_ctx);
    while ((uint32_t)(f->ops.now_ms(f->can_ctx) - start) < f->timeout_ms) {
        if (f->ops.kick) f->ops.kick(f->can_ctx);
        uint32_t rx_id;
        uint8_t rx_data[8];
        uint8_t rx_length;
        if (!f->ops.rx(f->can_ctx, &rx_id, rx_data, &rx_length)) continue;
        if (rx_id <= GFD_STOP_FAMILY_MAX) {
            f->counters.stop_dropped++; /* a stop frame is never an answer */
            continue;
        }
        if (rx_id < base || rx_id >= base + GFD_WINDOW) {
            f->counters.foreign_dropped++; /* another window: not what is waited for */
            continue;
        }
        memset(reply, 0, sizeof *reply);
        reply->slot = (uint8_t)((rx_id >> 8) & 0x7u);
        reply->type = (uint8_t)(rx_id & 0xFFu);
        reply->dlc = rx_length > 8u ? 8u : rx_length;
        memcpy(reply->payload, rx_data, 8);
        f->counters.answered++;
        return 1;
    }
    f->counters.timeouts++;
    return 0;
}

#endif /* HYDRA_UMC_GATEWAY_FIELD_H */
