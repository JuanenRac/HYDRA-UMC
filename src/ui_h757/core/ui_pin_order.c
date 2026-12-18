/* =============================================================================
 * HYDRA-UMC Firmware - src/ui_h757/core/ui_pin_order.c
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * The twin of PinOrderMaster in tools/ui_pin_order.py. Keep the two in the same order of steps: tests/test_ui_pin_order.py runs this file against the reference.
 */
#include "ui_pin_order.h"

#define TAG_BYTES 30u
#define REQ_PAYLOAD 4u
#define RESULT_PAYLOAD 5u
#define ORDER_PAYLOAD 37u /* op, counter (4), mac (32) */
#define COUNTER_MAX 0xFFFFFFFFu

static const char k_tag[TAG_BYTES + 1u] = "hydra-umc/operator-pin-order/1";

static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

static uint32_t get32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

void ui_pin_order_mac(const uint8_t *key, uint8_t op, uint32_t counter, uint8_t out[UI_PIN_ORDER_MAC_BYTES])
{
    uint8_t message[TAG_BYTES + 5u];
    for (uint32_t i = 0; i < TAG_BYTES; i++) {
        message[i] = (uint8_t)k_tag[i];
    }
    message[TAG_BYTES] = op;
    put32(message + TAG_BYTES + 1u, counter);
    ui_hmac_sha256(key, UI_PIN_ORDER_KEY_BYTES, message, sizeof(message), out);
}

ui_pin_order_result_t ui_pin_order_check(const uint8_t *key, uint8_t enabled, uint32_t last_counter, uint8_t op, uint32_t counter, const uint8_t *mac)
{
    uint8_t expected[UI_PIN_ORDER_MAC_BYTES];
    unsigned difference = 0;
    if (!enabled || key == 0) {
        return UI_PIN_ORDER_DISABLED;
    }
    if (op != UI_PIN_ORDER_OP_RESET || counter < 1u || counter > COUNTER_MAX) {
        return UI_PIN_ORDER_BAD_ORDER;
    }
    ui_pin_order_mac(key, op, counter, expected);
    for (unsigned i = 0; i < UI_PIN_ORDER_MAC_BYTES; i++) {
        difference |= (unsigned)(expected[i] ^ mac[i]); /* every byte is looked at: the time does not tell where they differ */
    }
    if (difference != 0u) {
        return UI_PIN_ORDER_BAD_MAC;
    }
    if (counter <= last_counter) {
        return UI_PIN_ORDER_REPLAY;
    }
    return UI_PIN_ORDER_APPLIED;
}

void ui_pin_order_init(ui_pin_order_t *m, ui_link_transact_t transact, void *context, ui_pin_store_t *store, const ui_pin_order_counter_t *counter, const uint8_t *key,
                       uint8_t enabled, uint32_t period_ms, uint32_t attempts)
{
    uint8_t *raw = (uint8_t *)m;
    for (uint32_t i = 0; i < sizeof(*m); i++) {
        raw[i] = 0;
    }
    m->transact = transact;
    m->context = context;
    m->store = store;
    m->counter = *counter;
    m->key = key;
    m->enabled = enabled ? 1u : 0u;
    m->period_ms = period_ms;
    m->attempts = (attempts < 1u) ? 1u : (attempts > UI_PIN_ORDER_ATTEMPTS_MAX ? UI_PIN_ORDER_ATTEMPTS_MAX : attempts);
    m->last_poll = -1000000000;
    m->last_result = -1;
}

/* One request and its answer; 1 when the answer is a whole, right, fresh frame of a type the Jetson may answer with (then kind and payload are set), else 0. */
static int ask(ui_pin_order_t *m, uint8_t kind, const uint8_t *payload, uint32_t payload_length, uint64_t now_ms, uint8_t *answer_kind, uint8_t *answer, uint32_t *answer_length)
{
    uint8_t request[UI_LINK_MAX_FRAME];
    uint8_t frame[UI_LINK_MAX_FRAME];
    uint32_t length;
    int32_t got;
    uint8_t got_kind;
    uint16_t got_sequence;
    const uint8_t *body;
    uint32_t body_length;
    m->sequence = (uint16_t)(m->sequence + 1u);
    length = ui_link_encode(kind, m->sequence, payload, payload_length, request);
    m->transactions++;
    got = m->transact(m->context, request, length, frame, UI_LINK_MAX_FRAME, now_ms);
    if (got < 0 || !ui_link_decode_frame(frame, (uint32_t)got, &got_kind, &got_sequence, &body, &body_length) || got_sequence != m->sequence) {
        return 0; /* an answer for another request is never believed */
    }
    if (got_kind != UI_PIN_ORDER_T_ORDER && got_kind != UI_PIN_ORDER_T_NONE) {
        return 0;
    }
    *answer_kind = got_kind;
    *answer_length = body_length;
    for (uint32_t i = 0; i < body_length && i < ORDER_PAYLOAD; i++) {
        answer[i] = body[i];
    }
    return 1;
}

/* The decision for an order that arrived; the PIN is erased only for APPLIED, after the counter is saved. */
static ui_pin_order_result_t decide(ui_pin_order_t *m, uint8_t op, uint32_t counter, const uint8_t *mac)
{
    uint32_t known = 0;
    ui_pin_order_result_t result;
    int loaded = m->counter.load(m->counter.context, &known);
    if (m->enabled && m->key != 0 && loaded != 0) {
        return UI_PIN_ORDER_WRITE_FAILED; /* the greatest counter cannot be read: nothing is obeyed */
    }
    result = ui_pin_order_check(m->key, m->enabled, loaded == 0 ? known : 0u, op, counter, mac);
    if (result != UI_PIN_ORDER_APPLIED) {
        return result;
    }
    if (m->counter.save(m->counter.context, counter) != 0) {
        return UI_PIN_ORDER_WRITE_FAILED; /* the order is not spent, so the PIN stays */
    }
    if (ui_pin_erase(m->store) != 0) {
        return UI_PIN_ORDER_WRITE_FAILED; /* the PIN may be half there, the order is spent */
    }
    return UI_PIN_ORDER_APPLIED;
}

int32_t ui_pin_order_step(ui_pin_order_t *m, uint64_t now_ms)
{
    uint8_t request[REQ_PAYLOAD];
    uint8_t answer[ORDER_PAYLOAD];
    uint8_t kind;
    uint32_t length;
    uint32_t known = 0;
    uint32_t counter;
    ui_pin_order_result_t result;
    uint8_t report[RESULT_PAYLOAD];
    if (!m->enabled || (int64_t)now_ms - m->last_poll < (int64_t)m->period_ms) {
        return -1;
    }
    m->last_poll = (int64_t)now_ms;
    if (m->counter.load(m->counter.context, &known) != 0) {
        known = 0;
    }
    put32(request, known);
    if (!ask(m, UI_PIN_ORDER_T_REQ, request, REQ_PAYLOAD, now_ms, &kind, answer, &length) || kind != UI_PIN_ORDER_T_ORDER || length != ORDER_PAYLOAD) {
        return -1;
    }
    counter = get32(answer + 1);
    result = decide(m, answer[0], counter, answer + 5);
    m->last_result = (int32_t)result;
    if (result == UI_PIN_ORDER_APPLIED) {
        m->applied++;
    } else {
        m->refused++;
    }
    put32(report, counter);
    report[4] = (uint8_t)result;
    for (uint32_t attempt = 0; attempt < m->attempts; attempt++) {
        if (ask(m, UI_PIN_ORDER_T_RESULT, report, RESULT_PAYLOAD, now_ms, &kind, answer, &length)) {
            break;
        }
    }
    return (int32_t)result;
}
