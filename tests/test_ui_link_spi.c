/* =============================================================================
 * HYDRA-UMC Firmware - tests/test_ui_link_spi.c
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * Host test of the cable between the exchange of the display with the Jetson and SPI3 (src/ui_h757/core/ui_link_spi.c) against a double of the line and of the host: two
 * transactions with READY between them, a late READY, a READY that never rises, a lost, damaged or foreign answer, a peripheral that fails, the line busy, the retries bounded,
 * and the whole exchange of ui_link.c running over the cable. The random run uses a fixed seed. Evidence: simulator.
 *
 *   cc -std=c11 -Wall -Wextra -DHYDRA_UI_LINK_SPI=1 -Isrc/ui_h757/core -o test_ui_link_spi tests/test_ui_link_spi.c src/ui_h757/core/ui_link_spi.c \
 *      src/ui_h757/core/ui_link.c src/ui_h757/core/ui_pin.c
 */
#include <stdio.h>
#include <string.h>

#include "ui_link_spi.h"
#include "ui_pin.h"

#if !HYDRA_UI_LINK_SPI
#error "this test is for the unit with its switch on: build it with -DHYDRA_UI_LINK_SPI=1"
#endif

static int failures = 0;
#define CHECK(cond, msg) do { if (!(cond)) { printf("  FAIL: %s (line %d)\n", (msg), __LINE__); failures++; } } while (0)

enum { FAULT_NONE = 0, FAULT_LOSE, FAULT_CORRUPT, FAULT_WRONG_SEQUENCE, FAULT_TRUNCATE, FAULT_NEVER_READY, FAULT_LATE };
#define MAX_LOG 64
#define MAX_PLAN 16

typedef struct {
    uint8_t plan[MAX_PLAN];      /* the fault of answer n (1-based); beyond the plan every answer is good */
    uint32_t fail_send_mask;     /* bit n: the n-th send fails (1-based) */
    uint32_t fail_receive_mask;
    uint32_t busy_mask;          /* bit n: the n-th acquisition is refused */
    uint32_t late_polls;
    uint32_t random_state;       /* 0: no random faults */
    int zone;
    /* state */
    uint32_t sends, receives, acquisitions, answers, polls, ready_calls;
    int holding;
    int never_ready;
    uint32_t late_left;
    uint32_t clock_ms;
    uint8_t staged[UI_LINK_SPI_ANSWER_WINDOW];
    char log[MAX_LOG];
    uint32_t log_length;
    uint32_t releases;
} double_t_;

static void note(double_t_ *d, char c)
{
    if (d->log_length < MAX_LOG - 1u) {
        d->log[d->log_length++] = c;
        d->log[d->log_length] = '\0';
    }
}

static uint32_t next_random(double_t_ *d)
{
    d->random_state = d->random_state * 1664525u + 1013904223u;
    return d->random_state >> 8;
}

static int op_acquire(void *ctx)
{
    double_t_ *d = (double_t_ *)ctx;
    d->acquisitions++;
    if (d->acquisitions < 32u && (d->busy_mask & (1u << d->acquisitions))) {
        note(d, 'b');
        return 0;
    }
    d->holding = 1;
    note(d, 'a');
    return 1;
}

static void op_release(void *ctx)
{
    double_t_ *d = (double_t_ *)ctx;
    d->holding = 0;
    d->releases++;
    note(d, 'r');
}

static uint32_t build_answer(double_t_ *d, const uint8_t *request, uint8_t *frame)
{
    uint8_t payload[10] = {1u, 0u, 23u, 0u, 0u, 0u, 0u, 0u, 0u, 0u};
    uint16_t sequence = (uint16_t)(request[2] | ((uint16_t)request[3] << 8));
    payload[1] = (uint8_t)d->zone;
    return ui_link_encode(UI_LINK_T_STATUS, sequence, payload, sizeof payload, frame);
}

static int op_send(void *ctx, const uint8_t *tx, uint32_t length)
{
    double_t_ *d = (double_t_ *)ctx;
    uint8_t frame[UI_LINK_MAX_FRAME];
    uint32_t n, used, fault = FAULT_NONE;
    (void)length;
    d->sends++;
    note(d, 's');
    if (d->sends < 32u && (d->fail_send_mask & (1u << d->sends))) {
        return 0;
    }
    d->answers++;
    n = d->answers;
    if (n >= 1u && n <= MAX_PLAN) {
        fault = d->plan[n - 1u];
    }
    if (d->random_state != 0u) {
        uint32_t roll = next_random(d) % 100u;
        if (roll < 15u) {
            fault = FAULT_LOSE;
        } else if (roll < 30u) {
            fault = FAULT_CORRUPT;
        } else if (roll < 50u) {
            fault = FAULT_LATE;
        }
    }
    memset(d->staged, 0xFF, sizeof d->staged);
    used = build_answer(d, tx, frame);
    if (fault == FAULT_WRONG_SEQUENCE) {
        uint32_t body = used - 4u;
        uint32_t crc;
        frame[2] = (uint8_t)(frame[2] + 1u); /* another request's number, with a right CRC */
        crc = ui_crc32(frame, body);
        frame[body] = (uint8_t)crc;
        frame[body + 1u] = (uint8_t)(crc >> 8);
        frame[body + 2u] = (uint8_t)(crc >> 16);
        frame[body + 3u] = (uint8_t)(crc >> 24);
    }
    if (fault == FAULT_CORRUPT) {
        frame[8] ^= 0x40u;
    }
    if (fault == FAULT_TRUNCATE) {
        frame[4] = (uint8_t)((UI_LINK_MAX_PAYLOAD + 40u) & 0xFFu);
        frame[5] = (uint8_t)((UI_LINK_MAX_PAYLOAD + 40u) >> 8);
    }
    if (fault != FAULT_LOSE) {
        memcpy(d->staged, frame, used);
    }
    d->polls = 0;
    d->never_ready = fault == FAULT_NEVER_READY;
    d->late_left = fault == FAULT_LATE ? d->late_polls : 0u;
    return 1;
}

static int op_ready(void *ctx)
{
    double_t_ *d = (double_t_ *)ctx;
    d->ready_calls++;
    note(d, 'y');
    if (d->never_ready) {
        return 0;
    }
    if (d->late_left > 0u) {
        d->late_left--;
        return 0;
    }
    return 1;
}

static void op_pause(void *ctx, uint32_t ms)
{
    ((double_t_ *)ctx)->clock_ms += ms;
}

static int op_receive(void *ctx, uint8_t *rx, uint32_t length)
{
    double_t_ *d = (double_t_ *)ctx;
    d->receives++;
    note(d, 'v');
    if (d->receives < 32u && (d->fail_receive_mask & (1u << d->receives))) {
        return 0;
    }
    memcpy(rx, d->staged, length);
    memset(d->staged, 0xFF, sizeof d->staged);
    return 1;
}

static const ui_link_spi_ops_t OPS = {op_acquire, op_release, op_send, op_receive, op_ready, op_pause};

static void start(ui_link_spi_t *a, double_t_ *d, int ready_known, uint8_t attempts)
{
    ui_link_spi_config_t cfg;
    ui_link_spi_default_config(&cfg);
    cfg.ready_known = (uint8_t)ready_known;
    cfg.max_attempts = attempts;
    memset(d, 0, sizeof *d);
    d->late_polls = 3u;
    CHECK(ui_link_spi_init(a, &cfg, &OPS, d) == 1, "the starting numbers are accepted");
}

static int32_t status_request(ui_link_spi_t *a, uint8_t *answer, uint16_t sequence)
{
    uint8_t request[UI_LINK_MAX_FRAME];
    uint32_t length = ui_link_encode(UI_LINK_T_STATUS_REQ, sequence, 0, 0, request);
    return ui_link_spi_transact(a, request, length, answer, UI_LINK_MAX_FRAME, 0);
}

static void test_two_transactions_with_ready_between_them(void)
{
    ui_link_spi_t a;
    double_t_ d;
    uint8_t answer[UI_LINK_MAX_FRAME];
    uint8_t kind;
    uint16_t sequence;
    const uint8_t *payload;
    uint32_t payload_length;
    int32_t n;
    start(&a, &d, 1, 3);
    d.zone = 2;
    n = status_request(&a, answer, 5);
    CHECK(n == (int32_t)(UI_LINK_FRAME_OVERHEAD + 10u), "the answer frame came back");
    CHECK(n > 0 && ui_link_decode(answer, (uint32_t)n, &kind, &sequence, &payload, &payload_length) && sequence == 5u && kind == UI_LINK_T_STATUS && payload[1] == 2u, "it is the answer to the request");
    CHECK(strcmp(d.log, "asyvr") == 0, "acquire, send, ready, receive, release in that order");
    CHECK(a.counters.exchanges == 1u && a.counters.transactions == 2u && a.counters.answered == 1u && a.counters.retries == 0u, "counters of one exchange");
    CHECK(d.holding == 0, "the line is given back");
}

static void test_without_a_ready_line_it_waits_and_never_reads_it(void)
{
    ui_link_spi_t a;
    double_t_ d;
    uint8_t answer[UI_LINK_MAX_FRAME];
    start(&a, &d, 0, 3);
    CHECK(status_request(&a, answer, 1) > 0, "answered");
    CHECK(d.ready_calls == 0u, "READY was not read");
    CHECK(d.clock_ms == UI_LINK_SPI_ANSWER_WAIT_MS, "the wait of the configuration was made once");
}

static void test_a_late_ready_is_waited_for_and_a_dead_one_is_not_retried(void)
{
    ui_link_spi_t a;
    double_t_ d;
    uint8_t answer[UI_LINK_MAX_FRAME];
    start(&a, &d, 1, 3);
    d.plan[0] = FAULT_LATE;
    d.late_polls = 5u;
    CHECK(status_request(&a, answer, 1) > 0, "a late READY still gives the answer");
    CHECK(d.ready_calls == 6u && d.clock_ms == 5u * UI_LINK_SPI_READY_POLL_MS && a.counters.retries == 0u, "five reads low, then high");
    start(&a, &d, 1, 3);
    d.plan[0] = FAULT_NEVER_READY;
    CHECK(status_request(&a, answer, 2) == -1, "a READY that never rises ends the exchange");
    CHECK(d.sends == 1u && d.receives == 0u && a.counters.ready_timeouts == 1u && a.counters.retries == 0u && a.counters.gave_up == 1u, "no retry, no second transaction");
    CHECK(d.ready_calls == UI_LINK_SPI_READY_TIMEOUT_POLLS && d.holding == 0, "bounded reads and the line is given back");
    CHECK(status_request(&a, answer, 3) > 0, "the next exchange works again");
}

static void test_a_lost_or_damaged_answer_is_asked_for_again(void)
{
    ui_link_spi_t a;
    double_t_ d;
    uint8_t answer[UI_LINK_MAX_FRAME];
    start(&a, &d, 1, 3);
    d.plan[0] = FAULT_LOSE;
    CHECK(status_request(&a, answer, 9) > 0, "answered after a lost answer");
    CHECK(a.counters.no_frame == 1u && a.counters.retries == 1u && a.counters.transactions == 4u, "one window without a frame, one retry");
    start(&a, &d, 1, 3);
    d.plan[0] = FAULT_CORRUPT;
    d.plan[1] = FAULT_CORRUPT;
    CHECK(status_request(&a, answer, 9) > 0, "answered after two damaged answers");
    CHECK(a.counters.bad_crc == 2u && a.counters.retries == 2u, "two damaged frames were not believed");
    start(&a, &d, 1, 3);
    d.plan[0] = FAULT_WRONG_SEQUENCE;
    d.plan[1] = FAULT_WRONG_SEQUENCE;
    d.plan[2] = FAULT_WRONG_SEQUENCE;
    CHECK(status_request(&a, answer, 4) == -1, "an answer to another request is never taken");
    CHECK(a.counters.wrong_sequence == 3u, "three foreign answers");
    start(&a, &d, 1, 3);
    d.plan[0] = FAULT_TRUNCATE;
    CHECK(status_request(&a, answer, 4) > 0, "a length that does not fit the window is a window without a frame");
    CHECK(a.counters.no_frame == 1u, "counted as such");
}

static void test_the_retries_are_bounded(void)
{
    uint8_t attempts;
    for (attempts = 1u; attempts <= 5u; attempts++) {
        ui_link_spi_t a;
        double_t_ d;
        uint8_t answer[UI_LINK_MAX_FRAME];
        uint32_t i;
        start(&a, &d, 1, attempts);
        for (i = 0; i < MAX_PLAN; i++) {
            d.plan[i] = FAULT_CORRUPT;
        }
        CHECK(status_request(&a, answer, 1) == -1, "every answer damaged: nothing comes out");
        CHECK(d.sends == attempts && a.counters.transactions == 2u * attempts && a.counters.retries == (uint32_t)(attempts - 1u) && a.counters.gave_up == 1u, "exactly max_attempts tries");
    }
}

static void test_a_peripheral_that_fails_costs_one_try(void)
{
    ui_link_spi_t a;
    double_t_ d;
    uint8_t answer[UI_LINK_MAX_FRAME];
    start(&a, &d, 1, 3);
    d.fail_send_mask = 1u << 1;
    d.fail_receive_mask = 1u << 1;
    CHECK(status_request(&a, answer, 4) > 0, "answered after one failed send and one failed receive");
    CHECK(a.counters.spi_failures == 2u && a.counters.retries == 2u && d.holding == 0, "two tries spent, the line given back");
}

static void test_the_line_busy_is_not_touched(void)
{
    ui_link_spi_t a;
    double_t_ d;
    uint8_t answer[UI_LINK_MAX_FRAME];
    start(&a, &d, 1, 3);
    d.busy_mask = 1u << 1;
    CHECK(status_request(&a, answer, 1) == -1, "refused while the line is busy");
    CHECK(strcmp(d.log, "b") == 0 && d.sends == 0u && a.counters.line_busy == 1u && a.counters.exchanges == 0u, "nothing was clocked");
    CHECK(status_request(&a, answer, 2) > 0, "free again");
}

static void test_refused_numbers_and_requests(void)
{
    ui_link_spi_t a;
    double_t_ d;
    ui_link_spi_config_t cfg;
    uint8_t answer[UI_LINK_MAX_FRAME];
    uint8_t request[UI_LINK_MAX_FRAME];
    ui_link_spi_ops_t ops = OPS;
    memset(request, 0, sizeof request);
    memset(answer, 0, sizeof answer);
    start(&a, &d, 0, 3);
    ui_link_spi_default_config(&cfg);
    cfg.max_attempts = 0;
    CHECK(ui_link_spi_init(&a, &cfg, &OPS, &d) == 0, "no tries");
    CHECK(ui_link_spi_transact(&a, request, UI_LINK_FRAME_OVERHEAD, answer, UI_LINK_MAX_FRAME, 0) == -1, "a unit that did not start answers -1");
    ui_link_spi_default_config(&cfg);
    cfg.max_attempts = 11;
    CHECK(ui_link_spi_init(&a, &cfg, &OPS, &d) == 0, "too many tries");
    ui_link_spi_default_config(&cfg);
    cfg.ready_timeout_polls = 0;
    CHECK(ui_link_spi_init(&a, &cfg, &OPS, &d) == 0, "no reads of READY");
    ui_link_spi_default_config(&cfg);
    cfg.ready_poll_ms = 101u;
    CHECK(ui_link_spi_init(&a, &cfg, &OPS, &d) == 0, "a pause that is too long");
    ui_link_spi_default_config(&cfg);
    cfg.answer_wait_ms = 1001u;
    CHECK(ui_link_spi_init(&a, &cfg, &OPS, &d) == 0, "a wait that is too long");
    ui_link_spi_default_config(&cfg);
    cfg.ready_known = 1;
    ops.ready = 0;
    CHECK(ui_link_spi_init(&a, &cfg, &ops, &d) == 0, "a wired line with no way to read it");
    ops = OPS;
    ops.acquire = 0;
    CHECK(ui_link_spi_init(&a, &cfg, &ops, &d) == 0, "no way to ask for the line");
    CHECK(ui_link_spi_init(0, &cfg, &OPS, &d) == 0 && ui_link_spi_init(&a, 0, &OPS, &d) == 0 && ui_link_spi_init(&a, &cfg, 0, &d) == 0, "missing parts");
    start(&a, &d, 0, 3);
    CHECK(ui_link_spi_transact(&a, request, UI_LINK_FRAME_OVERHEAD - 1u, answer, UI_LINK_MAX_FRAME, 0) == -1, "a request shorter than a frame");
    CHECK(ui_link_spi_transact(&a, request, UI_LINK_MAX_FRAME + 1u, answer, UI_LINK_MAX_FRAME, 0) == -1, "a request longer than a frame");
    CHECK(ui_link_spi_transact(&a, request, UI_LINK_FRAME_OVERHEAD, answer, UI_LINK_MAX_FRAME - 1u, 0) == -1, "an answer buffer that cannot hold a frame");
    CHECK(ui_link_spi_transact(0, request, UI_LINK_FRAME_OVERHEAD, answer, UI_LINK_MAX_FRAME, 0) == -1, "no unit");
    CHECK(d.log_length == 0u, "none of them reached the line");
}

static void test_the_answer_length_of_a_window(void)
{
    uint8_t window[UI_LINK_SPI_ANSWER_WINDOW];
    memset(window, 0xFF, sizeof window);
    CHECK(ui_link_spi_answer_length(window, sizeof window) == 0u, "an idle window holds no frame");
    CHECK(ui_link_spi_answer_length(window, 3u) == 0u, "shorter than a header");
    window[0] = UI_LINK_SYNC;
    window[4] = 0;
    window[5] = 0;
    CHECK(ui_link_spi_answer_length(window, sizeof window) == UI_LINK_FRAME_OVERHEAD, "an empty payload");
    window[4] = (uint8_t)UI_LINK_MAX_PAYLOAD;
    window[5] = (uint8_t)(UI_LINK_MAX_PAYLOAD >> 8);
    CHECK(ui_link_spi_answer_length(window, sizeof window) == UI_LINK_MAX_FRAME, "the longest frame fills the window");
    CHECK(ui_link_spi_answer_length(window, UI_LINK_MAX_FRAME - 1u) == 0u, "a frame that would not fit");
    window[4] = (uint8_t)(UI_LINK_MAX_PAYLOAD + 1u);
    window[5] = (uint8_t)((UI_LINK_MAX_PAYLOAD + 1u) >> 8);
    CHECK(ui_link_spi_answer_length(window, sizeof window) == 0u, "a length no frame can have");
}

static void test_a_noisy_line_with_a_fixed_seed_is_the_same_run_every_time(void)
{
    ui_link_spi_counters_t first;
    uint32_t round;
    memset(&first, 0, sizeof first);
    for (round = 0; round < 2u; round++) {
        ui_link_spi_t a;
        double_t_ d;
        uint8_t answer[UI_LINK_MAX_FRAME];
        uint32_t i;
        uint32_t good = 0;
        start(&a, &d, 1, 3);
        d.random_state = 20240607u;
        d.late_polls = 7u;
        for (i = 1; i <= 300u; i++) {
            int32_t n = status_request(&a, answer, (uint16_t)i);
            if (n > 0) {
                uint8_t kind;
                uint16_t sequence;
                const uint8_t *payload;
                uint32_t payload_length;
                CHECK(ui_link_decode(answer, (uint32_t)n, &kind, &sequence, &payload, &payload_length) && sequence == (uint16_t)i, "a returned answer is whole and is the one asked for");
                good++;
            }
            CHECK(d.holding == 0, "the line is free after every exchange");
        }
        CHECK(good > 200u && good < 300u, "most exchanges get through, some do not");
        CHECK(a.counters.retries > 0u && a.counters.bad_crc > 0u && a.counters.no_frame > 0u, "the faults happened");
        CHECK(a.counters.transactions <= 2u * a.counters.exchanges * 3u, "the retries stayed bounded");
        CHECK(a.counters.answered == good && a.counters.answered + a.counters.gave_up == a.counters.exchanges, "every exchange ended one way");
        if (round == 0u) {
            first = a.counters;
        } else {
            CHECK(memcmp(&first, &a.counters, sizeof first) == 0, "the second run is the same as the first");
        }
    }
}

static void test_the_exchange_of_the_display_runs_over_the_cable(void)
{
    ui_link_spi_t a;
    double_t_ d;
    ui_link_master_t master;
    uint8_t picture[256];
    ui_link_event_t events[2];
    uint32_t count;
    start(&a, &d, 1, 3);
    d.zone = 3;
    ui_link_init(&master, ui_link_spi_transact, &a, picture, sizeof picture, 100u, 500u);
    count = ui_link_step(&master, 0u, events, 2u);
    CHECK(count == 2u && events[0].kind == UI_LINK_EV_HEARTBEAT && events[0].zone_level == 3u && events[1].kind == UI_LINK_EV_SPI_OK, "a heartbeat and an SPI success");
    d.plan[1] = FAULT_LOSE;
    d.plan[2] = FAULT_LOSE;
    d.plan[3] = FAULT_LOSE;
    count = ui_link_step(&master, 200u, events, 2u);
    CHECK(count == 1u && events[0].kind == UI_LINK_EV_SPI_ERROR, "three lost answers in a row are an SPI error for the view-model");
    count = ui_link_step(&master, 400u, events, 2u);
    CHECK(count == 2u && events[0].kind == UI_LINK_EV_HEARTBEAT, "and the link comes back");
}

int main(void)
{
    test_two_transactions_with_ready_between_them();
    test_without_a_ready_line_it_waits_and_never_reads_it();
    test_a_late_ready_is_waited_for_and_a_dead_one_is_not_retried();
    test_a_lost_or_damaged_answer_is_asked_for_again();
    test_the_retries_are_bounded();
    test_a_peripheral_that_fails_costs_one_try();
    test_the_line_busy_is_not_touched();
    test_refused_numbers_and_requests();
    test_the_answer_length_of_a_window();
    test_a_noisy_line_with_a_fixed_seed_is_the_same_run_every_time();
    test_the_exchange_of_the_display_runs_over_the_cable();
    if (failures != 0) {
        printf("test_ui_link_spi: %d check(s) FAILED\n", failures);
        return 1;
    }
    printf("ui_link_spi host logic tests passed\n");
    return 0;
}
