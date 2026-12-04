/* =============================================================================
 * HYDRA-UMC Firmware - host test of estop_announce.h: the announcement of the silence of the brain, from the brain to the tool head
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * Built twice: with the switch off (as it ships: nothing is sent, nothing is passed on) and with HYDRA_ESTOP_MASTER_ANNOUNCE=1 (the sender, the controller board that passes
 * the frame on and a model of the tool head, written here from the frame description and the rules of docs/ESTOP_ANNOUNCE.md, with the bus between them). Nothing here has
 * run on a board.
 * ===========================================================================*/
#include <stdio.h>
#include <string.h>
#include "estop_announce.h"

static int failures = 0;
#define CHECK(cond, msg) do { if (!(cond)) { printf("  FAIL: %s (line %d)\n", (msg), __LINE__); failures++; } } while (0)

#if HYDRA_ESTOP_MASTER_ANNOUNCE

/* The model of the head: it takes an announcement only while it hears the heartbeat of the master, only a newer sequence, only 0 or 40..500 ms and only from origin 0, and it
 * stops when the master has been silent for the LOWER of its own value and the announced one. */
typedef struct {
    uint32_t own_ms;
    uint32_t announced_ms; /* 0 = none */
    uint32_t last_heard_ms;
    int heard;
    int have_seq;
    uint16_t last_seq;
    int taken;
} Head_t;

static void head_init(Head_t *h, uint32_t own_ms)
{
    memset(h, 0, sizeof *h);
    h->own_ms = own_ms;
}

static void head_heartbeat(Head_t *h, uint32_t now) { h->heard = 1; h->last_heard_ms = now; }

static void head_frame(Head_t *h, uint32_t id, const uint8_t *d, uint8_t dlc, uint32_t now)
{
    if (id != 0x002u || dlc != 8u || d[0] != 0x04u || d[1] != 0x00u) return;
    if (d[6] != (uint8_t)(d[2] ^ 0xFFu) || d[7] != (uint8_t)(d[3] ^ 0xFFu)) return;
    const uint32_t ms = (uint32_t)(d[2] | ((uint32_t)d[3] << 8));
    const uint16_t seq = (uint16_t)(d[4] | ((uint16_t)d[5] << 8));
    if (ms != 0u && (ms < 40u || ms > 500u)) return;
    if (!h->heard || (uint32_t)(now - h->last_heard_ms) > h->own_ms) return;
    if (h->have_seq) {
        const uint16_t step = (uint16_t)(seq - h->last_seq);
        if (step < 1u || step > 0x7FFFu) return;
    }
    h->have_seq = 1;
    h->last_seq = seq;
    h->announced_ms = ms;
    h->taken++;
}

static uint32_t head_silence(const Head_t *h)
{
    return (h->announced_ms != 0u && h->announced_ms < h->own_ms) ? h->announced_ms : h->own_ms;
}

/* One frame from the brain, through the controller board, to the head. Returns 1 when the board passed it on. */
static int bus_to_head(Head_t *h, uint32_t id, const uint8_t *d, uint8_t dlc, uint32_t now)
{
    if (!EstopAnnounce_ShouldForward(id, d, dlc)) return 0;
    head_frame(h, id, d, dlc, now);
    return 1;
}

static void test_the_frame_bytes(void)
{
    uint8_t f[8];
    uint16_t ms = 0, seq = 0;
    EstopAnnounce_Encode(f, 50u, 0x0102u);
    const uint8_t golden[8] = {0x04, 0x00, 50, 0x00, 0x02, 0x01, (uint8_t)(50 ^ 0xFF), 0xFF};
    CHECK(memcmp(f, golden, 8) == 0, "50 ms, sequence 0x0102: the bytes of the frame description");
    CHECK(EstopAnnounce_Decode(f, 8, &ms, &seq) == 1 && ms == 50u && seq == 0x0102u, "it decodes back");
    EstopAnnounce_Encode(f, 500u, 0xFFFFu);
    CHECK(f[2] == 0xF4 && f[3] == 0x01 && f[6] == 0x0B && f[7] == 0xFE, "500 ms is 0x01F4 and its complements 0x0B, 0xFE");
    EstopAnnounce_Encode(f, 0u, 1u);
    CHECK(EstopAnnounce_Decode(f, 8, &ms, &seq) == 1 && ms == 0u, "0 (the head's own value back) is allowed");
    CHECK(EstopAnnounce_Decode(f, 8, 0, 0) == 1, "the outputs are optional");
}

static void test_what_is_not_an_announcement(void)
{
    uint8_t f[8];
    EstopAnnounce_Encode(f, 50u, 1u);
    CHECK(EstopAnnounce_Decode(f, 7, 0, 0) == 0 && EstopAnnounce_Decode(f, 0, 0, 0) == 0 && EstopAnnounce_Decode(0, 8, 0, 0) == 0, "a wrong length or no data");
    uint8_t g[8];
    memcpy(g, f, 8); g[0] = 0x03; CHECK(EstopAnnounce_Decode(g, 8, 0, 0) == 0, "another kind");
    memcpy(g, f, 8); g[1] = 0x10; CHECK(EstopAnnounce_Decode(g, 8, 0, 0) == 0, "another origin (the host)");
    memcpy(g, f, 8); g[1] = 0x01; CHECK(EstopAnnounce_Decode(g, 8, 0, 0) == 0, "another origin (a slot)");
    memcpy(g, f, 8); g[6] ^= 1; CHECK(EstopAnnounce_Decode(g, 8, 0, 0) == 0, "a damaged low complement");
    memcpy(g, f, 8); g[7] ^= 1; CHECK(EstopAnnounce_Decode(g, 8, 0, 0) == 0, "a damaged high complement");
    EstopAnnounce_Encode(g, 39u, 1u); CHECK(EstopAnnounce_Decode(g, 8, 0, 0) == 0, "39 ms is under the limit");
    EstopAnnounce_Encode(g, 501u, 1u); CHECK(EstopAnnounce_Decode(g, 8, 0, 0) == 0, "501 ms is over the limit");
    EstopAnnounce_Encode(g, 40u, 1u); CHECK(EstopAnnounce_Decode(g, 8, 0, 0) == 1, "40 ms is the lowest value");
    EstopAnnounce_Encode(g, 500u, 1u); CHECK(EstopAnnounce_Decode(g, 8, 0, 0) == 1, "500 ms is the highest value");
}

static void test_the_announcer(void)
{
    EstopAnnouncer_t a;
    uint8_t f[8];
    uint16_t ms = 0, seq = 0;
    EstopAnnouncer_Reset(&a, 1000u);
    CHECK(EstopAnnouncer_Tick(&a, 999u, f) == 0, "nothing before the start");
    CHECK(EstopAnnouncer_Tick(&a, 1000u, f) == 1 && EstopAnnounce_Decode(f, 8, &ms, &seq) == 1 && seq == 1u && ms == ESTOP_ANNOUNCE_SILENCE_MS, "the first frame carries sequence 1 and the silence of the file");
    CHECK(EstopAnnouncer_Tick(&a, 1000u, f) == 0, "one frame per period");
    CHECK(EstopAnnouncer_Tick(&a, 1000u + ESTOP_ANNOUNCE_PERIOD_MS - 1u, f) == 0, "not before the period has gone by");
    CHECK(EstopAnnouncer_Tick(&a, 1000u + ESTOP_ANNOUNCE_PERIOD_MS, f) == 1 && EstopAnnounce_Decode(f, 8, 0, &seq) == 1 && seq == 2u, "the next one carries sequence 2");
    /* a stall: one frame, not a burst */
    CHECK(EstopAnnouncer_Tick(&a, 5000u, f) == 1 && EstopAnnouncer_Tick(&a, 5000u, f) == 0, "after a stall one frame goes out, not a burst");
    /* the clock wraps */
    EstopAnnouncer_Reset(&a, 0xFFFFFFF0u);
    CHECK(EstopAnnouncer_Tick(&a, 0xFFFFFFF0u, f) == 1, "starts near the wrap");
    CHECK(EstopAnnouncer_Tick(&a, 0xFFFFFFF0u + ESTOP_ANNOUNCE_PERIOD_MS, f) == 1, "and goes on across the wrap of the 32 bit clock");
    /* the sequence wraps at 16 bits */
    a.seq = 0xFFFFu;
    a.next_ms = 0u;
    CHECK(EstopAnnouncer_Tick(&a, 0u, f) == 1 && EstopAnnounce_Decode(f, 8, 0, &seq) == 1 && seq == 0u, "the sequence wraps at 16 bits");
}

static void test_the_board_passes_on_only_what_a_head_takes(void)
{
    uint8_t f[8], g[8];
    EstopAnnounce_Encode(f, 50u, 1u);
    CHECK(EstopAnnounce_ShouldForward(ESTOP_ANNOUNCE_CAN_ID, f, 8) == 1, "a good frame on its identifier is passed on");
    CHECK(EstopAnnounce_ShouldForward(0x001u, f, 8) == 0 && EstopAnnounce_ShouldForward(0x003u, f, 8) == 0 && EstopAnnounce_ShouldForward(0x004u, f, 8) == 0, "another identifier is not");
    memcpy(g, f, 8); g[6] ^= 1;
    CHECK(EstopAnnounce_ShouldForward(ESTOP_ANNOUNCE_CAN_ID, g, 8) == 0, "a damaged frame is not");
    CHECK(EstopAnnounce_ShouldForward(ESTOP_ANNOUNCE_CAN_ID, f, 6) == 0, "a short frame is not");
}

static void test_brain_to_head(void)
{
    Head_t h;
    EstopAnnouncer_t a;
    uint8_t f[8];
    uint32_t t;
    int passed = 0;

    /* the head in its own 100 ms hears the heartbeat and the announcement of 50 ms: it stops sooner */
    head_init(&h, 100u);
    EstopAnnouncer_Reset(&a, 0u);
    for (t = 0u; t < 400u; t++) {
        if (t % 20u == 0u) head_heartbeat(&h, t);
        if (EstopAnnouncer_Tick(&a, t, f)) passed += bus_to_head(&h, ESTOP_ANNOUNCE_CAN_ID, f, 8, t);
    }
    CHECK(passed == 8 && h.taken == 8, "8 announcements in 400 ms, all taken by the head");
    CHECK(head_silence(&h) == (ESTOP_ANNOUNCE_SILENCE_MS < 100u ? ESTOP_ANNOUNCE_SILENCE_MS : 100u), "the head uses the lower of its own value and the announced one");

    /* a head that is more impatient than the brain stays so: the announcement never makes it more patient */
    head_init(&h, 40u);
    head_heartbeat(&h, 0u);
    EstopAnnounce_Encode(f, 500u, 1u);
    head_frame(&h, ESTOP_ANNOUNCE_CAN_ID, f, 8, 10u);
    CHECK(h.taken == 1 && head_silence(&h) == 40u, "500 ms announced to a head of 40 ms leaves 40 ms");

    /* not taken without the heartbeat of the master */
    head_init(&h, 100u);
    EstopAnnounce_Encode(f, 50u, 1u);
    head_frame(&h, ESTOP_ANNOUNCE_CAN_ID, f, 8, 10u);
    CHECK(h.taken == 0 && head_silence(&h) == 100u, "before any heartbeat the head ignores it");
    head_heartbeat(&h, 0u);
    head_frame(&h, ESTOP_ANNOUNCE_CAN_ID, f, 8, 200u);
    CHECK(h.taken == 0, "and when the heartbeat is older than its own silence");

    /* an older or repeated sequence changes nothing; an announced 0 gives the head its own value back */
    head_init(&h, 100u);
    head_heartbeat(&h, 0u);
    EstopAnnounce_Encode(f, 50u, 5u); head_frame(&h, ESTOP_ANNOUNCE_CAN_ID, f, 8, 1u);
    EstopAnnounce_Encode(f, 80u, 5u); head_frame(&h, ESTOP_ANNOUNCE_CAN_ID, f, 8, 2u);
    EstopAnnounce_Encode(f, 80u, 4u); head_frame(&h, ESTOP_ANNOUNCE_CAN_ID, f, 8, 3u);
    CHECK(h.taken == 1 && head_silence(&h) == 50u, "a repeated or older sequence is not taken");
    EstopAnnounce_Encode(f, 0u, 6u); head_frame(&h, ESTOP_ANNOUNCE_CAN_ID, f, 8, 4u);
    CHECK(head_silence(&h) == 100u, "an announced 0 gives the head its own value back");

    /* what the board does not pass on never reaches it, whatever the sender says */
    head_init(&h, 100u);
    head_heartbeat(&h, 0u);
    EstopAnnounce_Encode(f, 50u, 1u);
    f[1] = 0x10u; /* the origin of the host: not a claim a head takes */
    CHECK(bus_to_head(&h, ESTOP_ANNOUNCE_CAN_ID, f, 8, 1u) == 0 && h.taken == 0, "another origin is dropped by the board");
}

#else /* the switch is off, as it ships */

static void test_everything_is_silent_with_the_switch_off(void)
{
    EstopAnnouncer_t a;
    uint8_t f[8], g[8];
    EstopAnnouncer_Reset(&a, 0u);
    CHECK(EstopAnnouncer_Tick(&a, 0u, f) == 0 && EstopAnnouncer_Tick(&a, 100000u, f) == 0, "the announcer sends nothing");
    CHECK(a.seq == 0u, "and does not even count");
    EstopAnnounce_Encode(g, 50u, 1u);
    CHECK(EstopAnnounce_ShouldForward(ESTOP_ANNOUNCE_CAN_ID, g, 8) == 0, "a controller board passes nothing on, not even a well formed frame");
    CHECK(EstopAnnounce_Decode(g, 8, 0, 0) == 1, "the pure functions still work (they are used by the tests only)");
}

#endif

int main(void)
{
#if HYDRA_ESTOP_MASTER_ANNOUNCE
    test_the_frame_bytes();
    test_what_is_not_an_announcement();
    test_the_announcer();
    test_the_board_passes_on_only_what_a_head_takes();
    test_brain_to_head();
#else
    test_everything_is_silent_with_the_switch_off();
#endif
    if (failures) {
        printf("estop_announce: %d FAILED\n", failures);
        return 1;
    }
    printf("estop_announce: all passed\n");
    return 0;
}
