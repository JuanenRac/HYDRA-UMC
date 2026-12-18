/* =============================================================================
 * HYDRA-UMC Firmware - tests/test_gateway_field.c
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * Host test of the field tier of the gateway (src/mcu_stm32h757/Common/gateway_field.h) against a double of the field bus: the double records what is queued, plays a receive FIFO
 * and a clock that moves with every look. Cases: the identifier that is built from the slot and the type, the answer of the same window and its slot and type, the frames of another
 * window that are dropped, the stop family (0x000 to 0x004) that is never sent and never taken as an answer, a slot above 7, a refused frame, silence, the clamp of a length over 8,
 * the watchdog hook, and the refusal of a configuration that cannot work. Through the dispatch of the gateway: a request of tier 3 goes out, a stop identifier gives STATUS_ERROR and
 * puts nothing on the bus. Evidence: simulator.
 *
 *   cc -std=c11 -Wall -Wextra -Isrc/mcu_stm32h757/Common -Isrc/mcu_stm32h757/CM4/boot -o test_gateway_field tests/test_gateway_field.c
 */
#include <stdio.h>
#include <string.h>

#include "gateway_field.h"

static int failures = 0;
#define CHECK(cond, msg) do { if (!(cond)) { printf("  FAIL: %s (line %d)\n", (msg), __LINE__); failures++; } } while (0)

typedef struct {
    uint32_t id;
    uint8_t dlc;
    uint8_t data[8];
} Frame;

static uint32_t tick;
static unsigned tx_calls, kicks;
static uint32_t tx_id_seen;
static uint8_t tx_dlc_seen, tx_data_seen[8];
static int tx_accepts = 1;
static Frame rx_queue[8];
static unsigned rx_count, rx_read;

static int can_tx(void *ctx, uint32_t id, const uint8_t *data, uint8_t dlc)
{
    (void)ctx;
    tx_calls++;
    tx_id_seen = id;
    tx_dlc_seen = dlc;
    memcpy(tx_data_seen, data, 8);
    return tx_accepts;
}

static int can_rx(void *ctx, uint32_t *id, uint8_t *data, uint8_t *dlc)
{
    (void)ctx;
    if (rx_read >= rx_count) return 0;
    const Frame *f = &rx_queue[rx_read++];
    *id = f->id;
    *dlc = f->dlc;
    memcpy(data, f->data, 8);
    return 1;
}

static uint32_t can_now(void *ctx)
{
    (void)ctx;
    return tick++;
}

static void can_kick(void *ctx)
{
    (void)ctx;
    kicks++;
}

static void queue(uint32_t id, uint8_t dlc, uint8_t first)
{
    Frame *f = &rx_queue[rx_count++];
    f->id = id;
    f->dlc = dlc;
    for (unsigned i = 0; i < 8u; i++) f->data[i] = (uint8_t)(first + i);
}

static void reset(void)
{
    tick = 0u;
    tx_calls = kicks = 0u;
    tx_accepts = 1;
    rx_count = rx_read = 0u;
    tx_id_seen = 0xFFFFu;
}

static int on_self(void *ctx, uint8_t type, const uint8_t *payload, uint8_t dlc, GatewayReply *reply)
{
    (void)ctx; (void)type; (void)payload; (void)dlc; (void)reply;
    return 0;
}

static int on_stack(void *ctx, uint8_t slot, uint8_t type, const uint8_t *payload, uint8_t dlc, GatewayReply *reply)
{
    (void)ctx; (void)slot; (void)type; (void)payload; (void)dlc; (void)reply;
    return 0;
}

int main(void)
{
    const GatewayCanOps ops = {can_tx, can_rx, can_now, can_kick};
    const GatewayCanOps no_kick = {can_tx, can_rx, can_now, NULL};
    GatewayField_t field;
    GatewayReply reply;
    const uint8_t payload[8] = {1, 2, 3, 4, 5, 6, 7, 8};

    /* a configuration that cannot work is refused */
    CHECK(GatewayField_Init(&field, NULL, NULL, 200u) == 0, "no operations");
    CHECK(GatewayField_Init(&field, &(GatewayCanOps){NULL, can_rx, can_now, NULL}, NULL, 200u) == 0, "no transmit");
    CHECK(GatewayField_Init(&field, &(GatewayCanOps){can_tx, NULL, can_now, NULL}, NULL, 200u) == 0, "no receive");
    CHECK(GatewayField_Init(&field, &(GatewayCanOps){can_tx, can_rx, NULL, NULL}, NULL, 200u) == 0, "no clock");
    CHECK(GatewayField_Init(&field, &ops, NULL, 0u) == 0, "time-out 0");
    CHECK(GatewayField_Init(&field, &ops, NULL, 1001u) == 0, "time-out over 1000");
    CHECK(GatewayField_Init(&field, &ops, NULL, 1u) == 1 && GatewayField_Init(&field, &ops, NULL, 1000u) == 1, "the limits 1 and 1000 are good");

    /* an exchange: the identifier is slot << 8 | type, the answer of the same window comes back with its own slot and type */
    reset();
    CHECK(GatewayField_Init(&field, &ops, NULL, 20u) == 1, "init");
    queue(0x123UL + 2UL, 3u, 0x30);
    CHECK(GatewayField_Exchange(&field, 1u, 0x23u, payload, 4u, &reply) == 1, "an exchange");
    CHECK(tx_calls == 1u && tx_id_seen == 0x123UL && tx_dlc_seen == 4u && tx_data_seen[0] == 1u && tx_data_seen[3] == 4u && tx_data_seen[4] == 0u, "the frame went out on slot << 8 | type with its payload");
    CHECK(reply.slot == 1u && reply.type == 0x25u && reply.dlc == 3u && reply.payload[0] == 0x30u && kicks > 0u, "the answer, its slot and type and the watchdog hook");
    CHECK(field.counters.sent == 1u && field.counters.answered == 1u && field.counters.timeouts == 0u, "counted");

    /* an answer in another window is dropped and the wait goes on to the next frame of the window */
    reset();
    queue(0x2A0UL, 1u, 1);        /* another window */
    queue(0x127UL, 2u, 2);        /* the window of 0x100 to 0x13F: the answer */
    CHECK(GatewayField_Exchange(&field, 1u, 0x01u, payload, 0u, &reply) == 1 && reply.type == 0x27u && reply.slot == 1u && field.counters.foreign_dropped == 1u, "a frame of another window is dropped");
    CHECK(tx_dlc_seen == 0u && tx_data_seen[0] == 0u, "a request with no payload sends none");

    /* the stop family: never sent, however it is asked for */
    for (uint8_t type = 0u; type <= 4u; type++) {
        reset();
        const unsigned refused = (unsigned)field.counters.stop_refused;
        CHECK(GatewayField_Exchange(&field, 0u, type, payload, 8u, &reply) == 0 && tx_calls == 0u, "a stop identifier is not put on the bus");
        CHECK(field.counters.stop_refused == refused + 1u, "and it is counted");
    }
    reset();
    CHECK(GatewayField_Exchange(&field, 0u, 0x05u, payload, 0u, &reply) == 0 && tx_calls == 1u, "the first identifier after the family is sent (and the time runs out)");
    CHECK(field.counters.stop_refused == 5u, "five identifiers were refused, not six");

    /* a stop frame that comes in while waiting is never the answer, even in the window of the request */
    reset();
    queue(0x001UL, 8u, 9);
    queue(0x004UL, 8u, 9);
    queue(0x012UL, 1u, 4);
    CHECK(GatewayField_Exchange(&field, 0u, 0x10u, payload, 1u, &reply) == 1 && reply.type == 0x12u && reply.slot == 0u && field.counters.stop_dropped == 2u, "stop frames are dropped, the next frame of the window answers");

    /* a slot above 7 does not exist */
    reset();
    CHECK(GatewayField_Exchange(&field, 8u, 0x10u, payload, 1u, &reply) == 0 && tx_calls == 0u && field.counters.refused == 1u, "a slot above 7 is refused and nothing is queued");
    CHECK(GatewayField_Exchange(&field, 0xFFu, 0x10u, payload, 1u, &reply) == 0 && field.counters.refused == 2u, "so is 0xFF");

    /* the highest identifier */
    reset();
    queue(0x7FFUL, 2u, 7);
    CHECK(GatewayField_Exchange(&field, 7u, 0xFFu, payload, 1u, &reply) == 1 && tx_id_seen == 0x7FFUL && reply.slot == 7u && reply.type == 0xFFu, "0x7FF is the last identifier");

    /* a refused frame, a silent bus, a length over 8 */
    reset();
    tx_accepts = 0;
    CHECK(GatewayField_Exchange(&field, 1u, 0x10u, payload, 1u, &reply) == 0 && field.counters.tx_failed == 1u && rx_read == 0u, "a refused frame is an error and nothing is waited for");
    reset();
    const uint32_t timeouts = field.counters.timeouts;
    CHECK(GatewayField_Exchange(&field, 1u, 0x10u, payload, 12u, &reply) == 0 && field.counters.timeouts == timeouts + 1u && tx_dlc_seen == 8u, "silence ends in a time-out; a length over 8 goes out as 8");
    reset();
    queue(0x110UL, 12u, 1);
    CHECK(GatewayField_Exchange(&field, 1u, 0x10u, payload, 1u, &reply) == 1 && reply.dlc == 8u, "a received length over 8 is clamped");

    /* no watchdog hook still waits */
    reset();
    CHECK(GatewayField_Init(&field, &no_kick, NULL, 5u) == 1, "init without a hook");
    CHECK(GatewayField_Exchange(&field, 1u, 0x10u, payload, 1u, &reply) == 0 && kicks == 0u, "silence without a hook");

    /* through the dispatch of the gateway: tier 3 goes to the field, a stop identifier is STATUS_ERROR and never on the bus */
    {
        static IpcMailbox_t mailbox;
        GatewayOps gops = {on_self, on_stack, GatewayField_Exchange};
        Gateway_t g;
        IpcOps ipc;
        memset(&ipc, 0, sizeof ipc);
        CHECK(GatewayField_Init(&field, &ops, NULL, 20u) == 1, "init for the dispatch");
        CHECK(Gateway_Init(&g, &gops, &field, &ipc, NULL, &mailbox) == 1, "a gateway with the field tier");
        uint8_t wire[GW_FRAME_BYTES] = {0}, answer[GW_FRAME_BYTES];
        reset();
        queue(0x105UL, 2u, 0x60);
        wire[0] = GW_TARGET_FIELD; wire[1] = 1u; wire[2] = 0x01u; wire[3] = 1u; wire[4] = 0x99u;
        CHECK(Gateway_Dispatch(&g, wire, answer) == 1 && tx_id_seen == 0x101UL && answer[0] == GW_TARGET_FIELD && answer[1] == 1u && answer[2] == 0x05u && answer[3] == 2u && answer[4] == 0x60u, "tier 3 through the gateway");
        reset();
        wire[1] = 0u; wire[2] = 0x01u;
        CHECK(Gateway_Dispatch(&g, wire, answer) == 1 && tx_calls == 0u && answer[0] == GW_TARGET_FIELD && answer[2] == GW_FRAME_STATUS && answer[4] == GW_STATUS_ERROR, "the stop identifier 0x001 gives STATUS_ERROR and puts nothing on the bus");
        wire[2] = 0x02u;
        CHECK(Gateway_Dispatch(&g, wire, answer) == 1 && tx_calls == 0u && answer[4] == GW_STATUS_ERROR, "and so does 0x002");
        CHECK(g.counters.to_field == 3u && g.counters.field_errors == 2u, "counted by the gateway");
    }

    if (failures) {
        printf("gateway_field host tests: %d FAILED\n", failures);
        return 1;
    }
    printf("gateway_field host logic tests passed\n");
    return 0;
}
