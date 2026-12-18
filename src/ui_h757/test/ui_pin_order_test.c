/* =============================================================================
 * HYDRA-UMC Firmware - src/ui_h757/test/ui_pin_order_test.c
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * Host test of the order that resets the operator PIN, in C (src/ui_h757/core/ui_pin_order.c): the cases of the shared vectors (src/ui_h757/test/ui_pin_order_vectors.h, written from
 * tests/operator_pin_order_vectors.json) and the exchange with a Jetson double over a fake F-RAM: an order in time erases the PIN, and a replay, a forged MAC, a missing key, a counter
 * that cannot be read or saved, a write that fails, silence, a damaged frame and an answer for another request all leave it where it was. Evidence: simulator.
 *
 *   cc -std=c11 -Wall -Wextra -Isrc/ui_h757/core -Isrc/ui_h757/test -o ui_pin_order_test src/ui_h757/test/ui_pin_order_test.c src/ui_h757/core/ui_pin_order.c src/ui_h757/core/ui_link.c src/ui_h757/core/ui_pin.c
 */
#include <stdio.h>
#include <string.h>

#include "ui_pin_order.h"
#include "ui_pin_order_vectors.h"

static int failures;

#define CHECK(condition, text)                         \
    do {                                               \
        if (!(condition)) {                            \
            printf("  FAIL: %s (line %d)\n", text, __LINE__); \
            failures++;                                \
        }                                              \
    } while (0)

/* ---------------------------------------------------------------- the F-RAM and the counter cell */
typedef struct {
    uint8_t bytes[UI_PIN_RECORD_BYTES * UI_PIN_SLOTS];
    int fail_writes;
} fram_t;

static int fram_read(void *context, uint32_t offset, uint8_t *data, uint32_t length)
{
    fram_t *f = (fram_t *)context;
    memcpy(data, f->bytes + offset, length);
    return 0;
}

static int fram_write(void *context, uint32_t offset, const uint8_t *data, uint32_t length)
{
    fram_t *f = (fram_t *)context;
    if (f->fail_writes) {
        return 1;
    }
    memcpy(f->bytes + offset, data, length);
    return 0;
}

typedef struct {
    uint32_t value;
    int fail_load;
    int fail_save;
} cell_t;

static int cell_load(void *context, uint32_t *counter)
{
    cell_t *c = (cell_t *)context;
    if (c->fail_load) {
        return 1;
    }
    *counter = c->value;
    return 0;
}

static int cell_save(void *context, uint32_t counter)
{
    cell_t *c = (cell_t *)context;
    if (c->fail_save) {
        return 1;
    }
    c->value = counter;
    return 0;
}

/* ---------------------------------------------------------------- the Jetson double */
typedef enum { HOST_OK = 0, HOST_SILENT, HOST_CORRUPT, HOST_OTHER_SEQUENCE, HOST_SHORT_ORDER } host_mode_t;

typedef struct {
    host_mode_t mode;
    int order_waits;
    uint8_t op;
    uint32_t counter;
    uint8_t mac[32];
    int result_silent;
    uint32_t results_seen;
    uint32_t last_result_counter;
    uint8_t last_result;
    uint32_t last_asked_counter;
    uint32_t requests;
} host_t;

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

static int32_t host_transact(void *context, const uint8_t *request, uint32_t request_length, uint8_t *answer, uint32_t capacity, uint64_t now_ms)
{
    host_t *h = (host_t *)context;
    uint8_t kind;
    uint16_t sequence;
    const uint8_t *payload;
    uint32_t payload_length;
    uint8_t body[37];
    uint32_t length;
    int32_t out;
    (void)now_ms;
    (void)capacity;
    h->requests++;
    if (h->mode == HOST_SILENT || !ui_link_decode_frame(request, request_length, &kind, &sequence, &payload, &payload_length)) {
        return -1;
    }
    if (kind == UI_PIN_ORDER_T_REQ && payload_length == 4u) {
        h->last_asked_counter = get32(payload);
        if (h->order_waits) {
            body[0] = h->op;
            put32(body + 1, h->counter);
            memcpy(body + 5, h->mac, 32);
            length = h->mode == HOST_SHORT_ORDER ? 36u : 37u;
            out = (int32_t)ui_link_encode(UI_PIN_ORDER_T_ORDER, (uint16_t)(sequence + (h->mode == HOST_OTHER_SEQUENCE ? 1 : 0)), body, length, answer);
        } else {
            out = (int32_t)ui_link_encode(UI_PIN_ORDER_T_NONE, sequence, 0, 0, answer);
        }
    } else if (kind == UI_PIN_ORDER_T_RESULT && payload_length == 5u) {
        h->results_seen++;
        h->last_result_counter = get32(payload);
        h->last_result = payload[4];
        if (h->result_silent) {
            return -1;
        }
        out = (int32_t)ui_link_encode(UI_PIN_ORDER_T_NONE, sequence, 0, 0, answer);
    } else {
        return -1;
    }
    if (h->mode == HOST_CORRUPT) {
        answer[out - 1] ^= 0xFFu;
    }
    return out;
}

/* ---------------------------------------------------------------- one rig */
typedef struct {
    fram_t fram;
    cell_t cell;
    host_t host;
    ui_pin_store_t store;
    ui_pin_order_t order;
} rig_t;

static const uint8_t k_salt[UI_PIN_SALT_BYTES] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};

static void rig_start(rig_t *r, const uint8_t *key, uint8_t enabled)
{
    ui_pin_ports_t ports;
    ui_pin_order_counter_t counter;
    memset(r, 0, sizeof(*r));
    memset(r->fram.bytes, 0xFF, sizeof(r->fram.bytes));
    ports.read = fram_read;
    ports.write = fram_write;
    ports.context = &r->fram;
    ui_pin_init(&r->store, &ports, 1000u, 4u, 8u);
    CHECK(ui_pin_set(&r->store, "4821", k_salt) == UI_PIN_SET_OK, "the PIN is set");
    counter.load = cell_load;
    counter.save = cell_save;
    counter.context = &r->cell;
    ui_pin_order_init(&r->order, host_transact, &r->host, &r->store, &counter, key, enabled, 1000u, 3u);
    r->host.op = UI_PIN_ORDER_OP_RESET;
}

static void rig_order(rig_t *r, uint32_t counter)
{
    r->host.order_waits = 1;
    r->host.counter = counter;
    ui_pin_order_mac(ui_vec_pin_order_key, UI_PIN_ORDER_OP_RESET, counter, r->host.mac);
}

static void vectors(void)
{
    uint8_t mac[32];
    for (unsigned i = 0; i < UI_VEC_PIN_ORDER_CASES; i++) {
        const ui_vec_pin_order_case_t *c = &ui_vec_pin_order_cases[i];
        ui_pin_order_result_t got = ui_pin_order_check(c->has_key ? ui_vec_pin_order_key : 0, c->enabled, c->last, c->op, c->counter, c->mac);
        if ((int)got != (int)c->expect) {
            printf("  FAIL: vector %u gives %d, expected %d\n", i, (int)got, (int)c->expect);
            failures++;
        }
    }
    ui_pin_order_mac(ui_vec_pin_order_key, UI_PIN_ORDER_OP_RESET, 1u, mac);
    CHECK(memcmp(mac, ui_vec_pin_order_mac_1, 32) == 0, "the MAC of counter 1 is the one of the reference");
    ui_pin_order_mac(ui_vec_pin_order_key, UI_PIN_ORDER_OP_RESET, 7u, mac);
    CHECK(memcmp(mac, ui_vec_pin_order_mac_7, 32) == 0, "the MAC of counter 7 is the one of the reference");
    ui_pin_order_mac(ui_vec_pin_order_key, UI_PIN_ORDER_OP_RESET, 4294967295u, mac);
    CHECK(memcmp(mac, ui_vec_pin_order_mac_4294967295, 32) == 0, "the MAC of the largest counter is the one of the reference");
}

static void off_asks_nothing(void)
{
    rig_t r;
    rig_start(&r, ui_vec_pin_order_key, 0);
    rig_order(&r, 5u);
    for (uint64_t t = 0; t < 10000u; t += 100u) {
        CHECK(ui_pin_order_step(&r.order, t) == -1, "off: nothing decided");
    }
    CHECK(r.host.requests == 0u && r.order.transactions == 0u, "off: nothing goes on the link");
    CHECK(ui_pin_state(&r.store) == UI_PIN_STATE_SET, "off: the PIN stays");
}

static void good_order_erases(void)
{
    rig_t r;
    rig_start(&r, ui_vec_pin_order_key, 1);
    rig_order(&r, 5u);
    CHECK(ui_pin_order_step(&r.order, 0) == UI_PIN_ORDER_APPLIED, "an order in time is applied");
    CHECK(ui_pin_state(&r.store) == UI_PIN_STATE_UNSET, "the PIN is gone");
    CHECK(r.cell.value == 5u, "the counter is kept");
    CHECK(r.host.results_seen == 1u && r.host.last_result_counter == 5u && r.host.last_result == UI_PIN_ORDER_APPLIED, "the Jetson heard the result");
    CHECK(r.order.transactions == 2u && r.order.applied == 1u, "one request and one result");
    CHECK(ui_pin_verify(&r.store, "4821") == UI_PIN_UNAVAILABLE, "the old PIN lets nothing in");
}

static void replay_and_forgery_leave_the_pin(void)
{
    rig_t r;
    rig_start(&r, ui_vec_pin_order_key, 1);
    r.cell.value = 9u;
    rig_order(&r, 9u);
    CHECK(ui_pin_order_step(&r.order, 0) == UI_PIN_ORDER_REPLAY, "an order of the last counter is a replay");
    CHECK(ui_pin_state(&r.store) == UI_PIN_STATE_SET, "replay: the PIN stays");
    rig_order(&r, 4u);
    CHECK(ui_pin_order_step(&r.order, 1000) == UI_PIN_ORDER_REPLAY, "an older order is a replay");
    rig_order(&r, 10u);
    r.host.mac[31] ^= 1u;
    CHECK(ui_pin_order_step(&r.order, 2000) == UI_PIN_ORDER_BAD_MAC, "one bit of the MAC changed");
    CHECK(ui_pin_state(&r.store) == UI_PIN_STATE_SET && r.cell.value == 9u, "forgery: the PIN and the counter stay");
    rig_order(&r, 10u);
    r.host.op = 2u;
    CHECK(ui_pin_order_step(&r.order, 3000) == UI_PIN_ORDER_BAD_ORDER, "an operation nobody knows");
    CHECK(r.host.last_result == UI_PIN_ORDER_BAD_ORDER && r.order.refused == 4u, "the refusals are counted and told");
    CHECK(r.host.last_asked_counter == 9u, "the request tells the greatest counter obeyed");
}

static void no_key_and_unreadable_counter(void)
{
    rig_t r;
    rig_start(&r, 0, 1);
    rig_order(&r, 5u);
    CHECK(ui_pin_order_step(&r.order, 0) == UI_PIN_ORDER_DISABLED, "no key says disabled");
    CHECK(ui_pin_state(&r.store) == UI_PIN_STATE_SET, "no key: the PIN stays");
    rig_start(&r, ui_vec_pin_order_key, 1);
    rig_order(&r, 5u);
    r.cell.fail_load = 1;
    CHECK(ui_pin_order_step(&r.order, 0) == UI_PIN_ORDER_WRITE_FAILED, "a counter that cannot be read obeys nothing");
    CHECK(ui_pin_state(&r.store) == UI_PIN_STATE_SET, "unreadable counter: the PIN stays");
}

static void failed_writes_leave_the_pin_or_spend_the_order(void)
{
    rig_t r;
    rig_start(&r, ui_vec_pin_order_key, 1);
    rig_order(&r, 5u);
    r.cell.fail_save = 1;
    CHECK(ui_pin_order_step(&r.order, 0) == UI_PIN_ORDER_WRITE_FAILED, "a counter that cannot be saved");
    CHECK(ui_pin_state(&r.store) == UI_PIN_STATE_SET && r.cell.value == 0u, "unsaved counter: the PIN stays and the order is not spent");
    r.cell.fail_save = 0;
    r.fram.fail_writes = 1;
    CHECK(ui_pin_order_step(&r.order, 1000) == UI_PIN_ORDER_WRITE_FAILED, "an erase that fails");
    CHECK(r.cell.value == 5u, "failed erase: the order is spent");
    CHECK(ui_pin_state(&r.store) == UI_PIN_STATE_SET, "failed erase: the record is still readable");
}

static void silence_damage_and_wrong_answers(void)
{
    rig_t r;
    host_mode_t modes[] = {HOST_SILENT, HOST_CORRUPT, HOST_OTHER_SEQUENCE, HOST_SHORT_ORDER};
    for (unsigned i = 0; i < 4u; i++) {
        rig_start(&r, ui_vec_pin_order_key, 1);
        rig_order(&r, 5u);
        r.host.mode = modes[i];
        CHECK(ui_pin_order_step(&r.order, 0) == -1, "an answer that cannot be believed decides nothing");
        CHECK(ui_pin_state(&r.store) == UI_PIN_STATE_SET && r.cell.value == 0u, "it leaves the PIN and the counter");
    }
}

static void period_and_result_retries(void)
{
    rig_t r;
    rig_start(&r, ui_vec_pin_order_key, 1);
    CHECK(ui_pin_order_step(&r.order, 0) == -1 && r.host.requests == 1u, "the first poll");
    CHECK(ui_pin_order_step(&r.order, 999) == -1 && r.host.requests == 1u, "not before the period");
    CHECK(ui_pin_order_step(&r.order, 1000) == -1 && r.host.requests == 2u, "after the period");
    rig_start(&r, ui_vec_pin_order_key, 1);
    rig_order(&r, 5u);
    r.host.result_silent = 1;
    CHECK(ui_pin_order_step(&r.order, 0) == UI_PIN_ORDER_APPLIED, "applied even if the Jetson never answers the result");
    CHECK(r.host.results_seen == 3u && r.order.transactions == 4u, "the result is sent as many times as the attempts, no more");
}

int main(void)
{
    vectors();
    off_asks_nothing();
    good_order_erases();
    replay_and_forgery_leave_the_pin();
    no_key_and_unreadable_counter();
    failed_writes_leave_the_pin_or_spend_the_order();
    silence_damage_and_wrong_answers();
    period_and_result_retries();
    printf("ui_pin_order: %s\n", failures == 0 ? "PASS" : "FAIL");
    return failures == 0 ? 0 : 1;
}
