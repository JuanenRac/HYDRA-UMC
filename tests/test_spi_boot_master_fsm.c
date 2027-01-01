/* =============================================================================
 * HYDRA-UMC Firmware - host test of spi_boot_master_fsm.h (the state machine of the bootloader as SPI master)
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * The Jetson is a double that serves an image blob page by page and can be made to misbehave; the staging slot and the verification are doubles too. Every exchange is two
 * transactions with the READY line between them: the double records the order of the events ('S' order sent, 'Y' READY read, 'R' answer window clocked) and the answer is
 * put at the start of a window of idle bytes. The frames of a clean session are compared with the golden ones that the Python model builds
 * (tests/spi_boot_master_vectors.h). Nothing here touches the SPI peripheral.
 */
#include <stdio.h>
#include <string.h>
#include "spi_boot_master_fsm.h"
#include "spi_boot_master_vectors.h"

static int failures = 0;
#define CHECK(cond, msg) do { if (!(cond)) { printf("  FAIL: %s (line %d)\n", (msg), __LINE__); failures++; } } while (0)

#define BLOB_MAX 2048u

typedef struct {
    /* the host double */
    uint8_t blob[BLOB_MAX];
    uint32_t size;               /* the size it offers */
    uint16_t version[3];
    uint16_t min_bootloader[3];
    const char *target;
    int refuse;                  /* answer HELLO with REFUSE */
    int corrupt_offset;          /* corrupt the PAGE answer for this offset (-1: none) ... */
    unsigned corrupt_times;      /* ... this many times */
    int wrong_sequence;          /* answer with the sequence of another request */
    int never_ready;             /* the READY line stays low */
    int transfer_fails;          /* the first transaction (the order) fails */
    int receive_fails;           /* the second transaction (the answer window) fails */
    int silent;                  /* the host puts nothing in the window: idle bytes only */
    int corrupt_length_offset;   /* flip a bit of the length field of the PAGE answer for this offset (-1: none) ... */
    unsigned corrupt_length_times; /* ... this many times */
    int begin_fails;             /* the staging slot cannot be prepared */
    int token_present;
    /* what the machine did */
    uint8_t requests[16][SBM_MAX_FRAME];
    uint32_t request_bytes[16];
    unsigned request_count;
    unsigned transfers;          /* orders sent */
    unsigned receives;           /* answer windows clocked */
    char wire[512];              /* the events in order: S, Y, R */
    unsigned wire_len;
    uint8_t pending[SBM_MAX_FRAME];
    uint32_t pending_len;
    unsigned begin_calls;
    uint32_t begin_size;
    unsigned ready_calls;
    unsigned nonce_calls;
    /* the staging double */
    uint8_t staged[BLOB_MAX];
    uint32_t staged_bytes;
    int valid;
    unsigned invalidated;
    unsigned marked_valid;
    unsigned verify_calls;
    int verify_result;
    uint32_t verify_size;
    uint32_t verify_token_length;
    int stage_write_fails;
} World;

static void log_event(World *w, char event)
{
    if (w->wire_len + 1u < sizeof w->wire) w->wire[w->wire_len++] = event;
    w->wire[w->wire_len] = '\0';
}

static int op_send(void *ctx, const uint8_t *tx, uint32_t tx_len)
{
    World *w = (World *)ctx;
    uint8_t frame[SBM_MAX_FRAME];
    w->transfers++;
    log_event(w, 'S');
    w->pending_len = 0;
    if (w->transfer_fails) return 0;
    if (w->request_count < 16u) {
        memcpy(w->requests[w->request_count], tx, tx_len);
        w->request_bytes[w->request_count] = tx_len;
        w->request_count++;
    }
    uint8_t type = 0;
    uint16_t sequence = 0, length = 0;
    const uint8_t *payload = 0;
    if (Sbm_Decode(tx, tx_len, 0, &type, &sequence, &payload, &length) != SBM_OK) return 0;
    const uint16_t answer_sequence = w->wrong_sequence ? (uint16_t)(sequence + 1u) : sequence;
    uint8_t body[SBM_MAX_PAYLOAD];
    uint32_t body_length = 0;
    uint8_t answer = SBM_T_REFUSE;
    if (type == SBM_T_HELLO) {
        if (w->refuse) {
            answer = SBM_T_REFUSE;
        } else {
            answer = SBM_T_OFFER;
            Sbm_Put32(body, w->size);
            for (uint32_t i = 0; i < 3u; i++) {
                Sbm_Put16(body + 4 + 2u * i, w->version[i]);
                Sbm_Put16(body + 10 + 2u * i, w->min_bootloader[i]);
            }
            memset(body + 16, 0, SBM_TARGET_BYTES);
            for (uint32_t i = 0; i < SBM_TARGET_BYTES && w->target[i] != '\0'; i++) body[16 + i] = (uint8_t)w->target[i];
            body_length = SBM_OFFER_BYTES;
        }
    } else if (type == SBM_T_GET_PAGE) {
        const uint32_t offset = Sbm_Get32(payload), want = Sbm_Get32(payload + 4);
        answer = SBM_T_PAGE;
        Sbm_Put32(body, offset);
        memcpy(body + 4, w->blob + offset, want);
        body_length = 4u + want;
    } else if (type == SBM_T_GET_TOKEN) {
        answer = SBM_T_TOKEN;
        body_length = w->token_present ? 64u : 0u;
        for (uint32_t i = 0; i < body_length; i++) body[i] = (uint8_t)(0xA0u + i);
    }
    const uint32_t n = Sbm_Encode(frame, answer, answer_sequence, body, (uint16_t)body_length);
    CHECK(n <= sizeof frame, "the answer fits the buffer");
    if (type == SBM_T_GET_PAGE && w->corrupt_offset >= 0 && Sbm_Get32(payload) == (uint32_t)w->corrupt_offset && w->corrupt_times > 0u) {
        w->corrupt_times--;
        frame[12] ^= 0x40u; /* a bit flipped in the payload: the CRC no longer matches */
    }
    if (type == SBM_T_GET_PAGE && w->corrupt_length_offset >= 0 && Sbm_Get32(payload) == (uint32_t)w->corrupt_length_offset && w->corrupt_length_times > 0u) {
        w->corrupt_length_times--;
        frame[4] ^= 0x02u; /* the length field now says another size: the CRC no longer fits */
    }
    memcpy(w->pending, frame, n);
    w->pending_len = n;
    return 1;
}

static int op_receive(void *ctx, uint8_t *rx, uint32_t rx_len)
{
    World *w = (World *)ctx;
    w->receives++;
    log_event(w, 'R');
    if (w->receive_fails) return 0;
    memset(rx, 0xFF, rx_len); /* the window is clocked with idle bytes: what is not the answer stays idle */
    if (!w->silent && w->pending_len <= rx_len) memcpy(rx, w->pending, w->pending_len);
    w->pending_len = 0;
    return 1;
}

static int op_begin(void *ctx, uint32_t size)
{
    World *w = (World *)ctx;
    w->begin_calls++;
    w->begin_size = size;
    return !w->begin_fails;
}

static int op_ready(void *ctx) { World *w = (World *)ctx; w->ready_calls++; log_event(w, 'Y'); return !w->never_ready; }
static void op_nonce(void *ctx, uint8_t out[SBM_NONCE_BYTES]) { World *w = (World *)ctx; w->nonce_calls++; for (uint32_t i = 0; i < SBM_NONCE_BYTES; i++) out[i] = (uint8_t)i; }
static void op_invalidate(void *ctx) { World *w = (World *)ctx; w->invalidated++; w->valid = 0; w->staged_bytes = 0; }
static int op_stage_write(void *ctx, uint32_t offset, const uint8_t *data, uint32_t length)
{
    World *w = (World *)ctx;
    if (w->stage_write_fails || offset + length > BLOB_MAX) return 0;
    memcpy(w->staged + offset, data, length);
    if (offset + length > w->staged_bytes) w->staged_bytes = offset + length;
    return 1;
}
static int op_verify(void *ctx, uint32_t size, const uint16_t version[3], const uint8_t nonce[SBM_NONCE_BYTES], const uint8_t *token, uint32_t token_length)
{
    World *w = (World *)ctx;
    (void)version;
    (void)nonce;
    (void)token;
    w->verify_calls++;
    w->verify_size = size;
    w->verify_token_length = token_length;
    return w->verify_result;
}
static void op_mark_valid(void *ctx, const uint16_t version[3]) { World *w = (World *)ctx; (void)version; w->marked_valid++; w->valid = 1; }

static const SbmOps OPS = {op_send, op_receive, op_ready, op_nonce, op_invalidate, op_begin, op_stage_write, op_verify, op_mark_valid};

static void world_init(World *w, uint32_t size)
{
    memset(w, 0, sizeof *w);
    w->size = size;
    w->version[1] = 1; w->version[2] = 9; /* 0.1.9 */
    w->target = "H757-CM7";
    w->corrupt_offset = -1;
    w->corrupt_length_offset = -1;
    w->verify_result = 1;
    for (uint32_t i = 0; i < BLOB_MAX; i++) w->blob[i] = (uint8_t)(i * 7u + 3u);
}

static void config_init(SbmConfig *c)
{
    memset(c, 0, sizeof *c);
    c->enabled = 1;
    c->hw_id = SBM_HELLO_HW_ID;
    c->link_address = SBM_HELLO_LINK;
    memcpy(c->installed_version, SBM_HELLO_INSTALLED, sizeof c->installed_version);
    memcpy(c->bootloader_version, SBM_HELLO_BOOTLOADER, sizeof c->bootloader_version);
    c->target = SBM_JUDGE_BOARD_TARGET;
    c->max_image_bytes = SBM_JUDGE_MAX_IMAGE_BYTES;
    c->ready_timeout_polls = 8;
}

static uint32_t from_hex(const char *hex, uint8_t *out, uint32_t capacity)
{
    uint32_t n = 0;
    while (hex[2u * n] != '\0' && n < capacity) {
        unsigned v = 0;
        sscanf(hex + 2u * n, "%2x", &v);
        out[n++] = (uint8_t)v;
    }
    return n;
}

static SbmSession session;

int main(void)
{
    World w;
    SbmConfig cfg;

    /* the switch is on by default only where the CM7 owns the host link; with it off not a single callback is called */
    CHECK(HYDRA_BOOT_SPI_MASTER == (HYDRA_OWNER_HOST_SPI == HYDRA_OWNER_CM7), "the default of the build switch follows the owner of the host link");
    world_init(&w, SBM_SESSION_SIZE);
    config_init(&cfg);
    cfg.enabled = 0;
    CHECK(Sbm_Receive(&session, &cfg, &OPS, &w) == SBM_RESULT_DISABLED, "off: disabled");
    CHECK(session.why == SBM_WHY_SWITCH_OFF, "off: the reason");
    CHECK(w.transfers == 0 && w.receives == 0 && w.begin_calls == 0 && w.ready_calls == 0 && w.nonce_calls == 0 && w.invalidated == 0 && w.verify_calls == 0 && w.marked_valid == 0, "off: no callback is called");
    CHECK(session.transactions == 0u, "off: no transaction");

    /* a clean session: the requests are the golden ones of the model, the image is staged, verified once, and only then valid */
    world_init(&w, SBM_SESSION_SIZE);
    config_init(&cfg);
    CHECK(Sbm_Receive(&session, &cfg, &OPS, &w) == SBM_RESULT_ACCEPTED, "clean: accepted");
    CHECK(session.pages == 3u && session.frames == SBM_SESSION_REQUESTS, "clean: three pages and five frames");
    CHECK(w.request_count == SBM_SESSION_REQUESTS, "clean: five requests");
    for (unsigned i = 0; i < SBM_SESSION_REQUESTS && i < w.request_count; i++) {
        uint8_t want[SBM_MAX_FRAME];
        const uint32_t want_bytes = from_hex(SBM_SESSION_FRAMES[i], want, sizeof want);
        CHECK(w.request_bytes[i] == want_bytes && memcmp(w.requests[i], want, want_bytes) == 0, "clean: the request is the golden frame of the model");
    }
    CHECK(w.staged_bytes == SBM_SESSION_SIZE && memcmp(w.staged, w.blob, SBM_SESSION_SIZE) == 0, "clean: the staged image is the offered one");
    CHECK(w.verify_calls == 1 && w.verify_size == SBM_SESSION_SIZE && w.marked_valid == 1 && w.valid == 1, "clean: verified once, then valid");
    CHECK(w.begin_calls == 1 && w.begin_size == SBM_SESSION_SIZE, "clean: the staging slot is prepared once, for the size of the offer");
    /* two transactions per exchange, the READY line between them: order, READY, answer window */
    CHECK(session.transactions == SBM_SESSION_TRANSACTIONS && w.transfers == SBM_SESSION_REQUESTS && w.receives == SBM_SESSION_REQUESTS, "clean: two transactions per exchange");
    CHECK(SBM_SESSION_ANSWER_WINDOW == SBM_ANSWER_WINDOW, "clean: the window of the vectors is the one of the header");
    {
        char want[512];
        want[0] = '\0';
        for (unsigned i = 0; i < SBM_SESSION_REQUESTS; i++) strcat(want, "SYR");
        CHECK(strcmp(w.wire, want) == 0, "clean: every order is followed by a READY read and then the answer window, never the other way round");
    }
    CHECK(w.verify_token_length == 0, "clean: no token asked for");

    /* a signed downgrade token is fetched and handed to the verification when it is wanted */
    world_init(&w, SBM_SESSION_SIZE);
    config_init(&cfg);
    cfg.token_wanted = 1;
    w.token_present = 1;
    CHECK(Sbm_Receive(&session, &cfg, &OPS, &w) == SBM_RESULT_ACCEPTED && w.verify_token_length == 64u, "token: handed to the verification");

    /* the verification refuses: the slot is never valid and is invalidated */
    world_init(&w, SBM_SESSION_SIZE);
    config_init(&cfg);
    w.verify_result = 0;
    CHECK(Sbm_Receive(&session, &cfg, &OPS, &w) == SBM_RESULT_REFUSED && session.why == SBM_WHY_VERIFY, "bad signature: refused");
    CHECK(w.marked_valid == 0 && w.valid == 0 && w.staged_bytes == 0, "bad signature: the slot is never valid and is empty");

    /* a damaged page is asked for again; three damaged answers end the attempt */
    world_init(&w, SBM_SESSION_SIZE);
    config_init(&cfg);
    w.corrupt_offset = 256;
    w.corrupt_times = 2;
    CHECK(Sbm_Receive(&session, &cfg, &OPS, &w) == SBM_RESULT_ACCEPTED && session.frames == SBM_SESSION_REQUESTS + 2u, "two damaged answers: retried and accepted");
    world_init(&w, SBM_SESSION_SIZE);
    config_init(&cfg);
    w.corrupt_offset = 256;
    w.corrupt_times = 3;
    CHECK(Sbm_Receive(&session, &cfg, &OPS, &w) == SBM_RESULT_FAILED && session.why == SBM_WHY_LINK, "three damaged answers: failed");
    CHECK(w.marked_valid == 0 && w.verify_calls == 0 && w.valid == 0, "three damaged answers: nothing verified, nothing valid");

    /* an answer for another request is retried and then fails */
    world_init(&w, SBM_SESSION_SIZE);
    config_init(&cfg);
    w.wrong_sequence = 1;
    CHECK(Sbm_Receive(&session, &cfg, &OPS, &w) == SBM_RESULT_FAILED && w.transfers == SBM_MAX_RETRIES, "wrong sequence: three tries, failed");

    /* the READY line never rises: no retry would help, and the answer window is never clocked */
    world_init(&w, SBM_SESSION_SIZE);
    config_init(&cfg);
    w.never_ready = 1;
    CHECK(Sbm_Receive(&session, &cfg, &OPS, &w) == SBM_RESULT_FAILED && w.transfers == 1u && w.ready_calls == cfg.ready_timeout_polls + 1u, "READY never rises: failed after the polls");
    CHECK(w.receives == 0u && session.transactions == 1u && w.wire[0] == 'S' && strchr(w.wire, 'R') == 0, "READY never rises: the answer is never clocked");

    /* the second transaction fails: asked again, then the attempt fails */
    world_init(&w, SBM_SESSION_SIZE);
    config_init(&cfg);
    w.receive_fails = 1;
    CHECK(Sbm_Receive(&session, &cfg, &OPS, &w) == SBM_RESULT_FAILED && session.why == SBM_WHY_LINK && w.transfers == SBM_MAX_RETRIES && w.receives == SBM_MAX_RETRIES, "answer window fails: three tries, failed");
    CHECK(session.transactions == 2u * SBM_MAX_RETRIES && w.valid == 0, "answer window fails: nothing staged");

    /* a host that puts nothing in the window (idle bytes only) is a damaged answer, not an answer */
    world_init(&w, SBM_SESSION_SIZE);
    config_init(&cfg);
    w.silent = 1;
    CHECK(Sbm_Receive(&session, &cfg, &OPS, &w) == SBM_RESULT_FAILED && session.why == SBM_WHY_LINK && strcmp(w.wire, "SYRSYRSYR") == 0, "silent host: three tries, failed");

    /* a damaged length field is asked for again; three of them end the attempt */
    world_init(&w, SBM_SESSION_SIZE);
    config_init(&cfg);
    w.corrupt_length_offset = 256;
    w.corrupt_length_times = 2;
    CHECK(Sbm_Receive(&session, &cfg, &OPS, &w) == SBM_RESULT_ACCEPTED && session.frames == SBM_SESSION_REQUESTS + 2u, "two damaged length fields: retried and accepted");
    world_init(&w, SBM_SESSION_SIZE);
    config_init(&cfg);
    w.corrupt_length_offset = 256;
    w.corrupt_length_times = 3;
    CHECK(Sbm_Receive(&session, &cfg, &OPS, &w) == SBM_RESULT_FAILED && session.why == SBM_WHY_LINK && w.verify_calls == 0 && w.valid == 0, "three damaged length fields: failed, nothing verified");

    /* the staging slot cannot be prepared: nothing is fetched */
    world_init(&w, SBM_SESSION_SIZE);
    config_init(&cfg);
    w.begin_fails = 1;
    CHECK(Sbm_Receive(&session, &cfg, &OPS, &w) == SBM_RESULT_FAILED && session.why == SBM_WHY_STAGE_BEGIN && w.begin_calls == 1u && w.request_count == 1u && w.valid == 0, "stage begin fails: failed after the hello");

    /* the answer windows of the vectors: the length of the frame that starts the window, or 0 */
    for (unsigned i = 0; i < sizeof SBM_WINDOWS / sizeof SBM_WINDOWS[0]; i++) {
        uint8_t window[SBM_ANSWER_WINDOW];
        const uint32_t got = from_hex(SBM_WINDOWS[i].window_hex, window, sizeof window);
        CHECK(got == SBM_WINDOWS[i].bytes, "window: the vector has the bytes it says");
        CHECK(Sbm_AnswerLength(window, got) == SBM_WINDOWS[i].answer_length, SBM_WINDOWS[i].name);
    }

    /* the peripheral fails */
    world_init(&w, SBM_SESSION_SIZE);
    config_init(&cfg);
    w.transfer_fails = 1;
    CHECK(Sbm_Receive(&session, &cfg, &OPS, &w) == SBM_RESULT_FAILED && w.transfers == SBM_MAX_RETRIES && w.valid == 0, "peripheral fails: failed");

    /* the host has nothing to offer */
    world_init(&w, SBM_SESSION_SIZE);
    config_init(&cfg);
    w.refuse = 1;
    CHECK(Sbm_Receive(&session, &cfg, &OPS, &w) == SBM_RESULT_REFUSED && session.why == SBM_WHY_HOST_HAS_NOTHING && w.request_count == 1u, "refuse: refused after the hello");

    /* an offer that does not fit is refused before a page is asked for */
    world_init(&w, 127u);
    config_init(&cfg);
    CHECK(Sbm_Receive(&session, &cfg, &OPS, &w) == SBM_RESULT_REFUSED && session.why == SBM_WHY_OFFER_BAD_SIZE && w.request_count == 1u, "size too small");
    world_init(&w, SBM_JUDGE_MAX_IMAGE_BYTES + 1u);
    config_init(&cfg);
    CHECK(Sbm_Receive(&session, &cfg, &OPS, &w) == SBM_RESULT_REFUSED && session.why == SBM_WHY_OFFER_BAD_SIZE && w.request_count == 1u, "size too big");
    world_init(&w, SBM_SESSION_SIZE);
    config_init(&cfg);
    w.target = "G474-CTRL";
    CHECK(Sbm_Receive(&session, &cfg, &OPS, &w) == SBM_RESULT_REFUSED && session.why == SBM_WHY_OFFER_WRONG_TARGET && w.request_count == 1u, "wrong target");
    world_init(&w, SBM_SESSION_SIZE);
    config_init(&cfg);
    w.min_bootloader[1] = 2; /* 0.2.0 */
    CHECK(Sbm_Receive(&session, &cfg, &OPS, &w) == SBM_RESULT_REFUSED && session.why == SBM_WHY_OFFER_BOOTLOADER_TOO_OLD && w.request_count == 1u, "bootloader too old");
    CHECK(w.verify_calls == 0 && w.marked_valid == 0, "refused offers verify and mark nothing");

    /* the staging slot cannot be written */
    world_init(&w, SBM_SESSION_SIZE);
    config_init(&cfg);
    w.stage_write_fails = 1;
    CHECK(Sbm_Receive(&session, &cfg, &OPS, &w) == SBM_RESULT_FAILED && session.why == SBM_WHY_STAGE_WRITE && w.valid == 0, "stage write fails: failed");

    /* an image of exactly one page and an image that is not a multiple of a page */
    world_init(&w, 256u);
    config_init(&cfg);
    CHECK(Sbm_Receive(&session, &cfg, &OPS, &w) == SBM_RESULT_ACCEPTED && session.pages == 1u, "one page");
    world_init(&w, 257u);
    config_init(&cfg);
    CHECK(Sbm_Receive(&session, &cfg, &OPS, &w) == SBM_RESULT_ACCEPTED && session.pages == 2u && w.staged_bytes == 257u, "257 bytes: two pages");

    if (failures == 0) printf("SPI_BOOT_MASTER_FSM=PASS\n");
    return failures == 0 ? 0 : 1;
}
