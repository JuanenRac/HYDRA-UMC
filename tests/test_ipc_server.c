/* =============================================================================
 * HYDRA-UMC Firmware - host test of ipc_server.h (the backend of the mailbox: the core that does not own the host link answers what the gateway posts)
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * The mailbox is the double of test_ipc_link.c: four semaphores taken by ONE core and released only by it. The gateway posts commands and takes the answers with the real operations of
 * ipc_link.h; the server under test is the other core. The handler is a double that answers, refuses, or answers with a length that does not fit. A command whose seal does not match, an
 * answer that cannot be posted and every missing argument are shown to fail closed: the gateway always gets an answer it can read, and the application is told. Nothing here touches a
 * semaphore, shared memory or a bus.
 */
#include <stdio.h>
#include <string.h>
#include "ipc_server.h"

static int failures = 0;
#define CHECK(cond, msg) do { if (!(cond)) { printf("  FAIL: %s (line %d)\n", (msg), __LINE__); failures++; } } while (0)

enum { GATEWAY = 0, BACKEND = 1 };

typedef struct {
    int owner[IPC_HSEM_CHANNELS];
    uint32_t now;
} World;

typedef struct { World *world; int core; } Core;

static World world;
static IpcMailbox_t mailbox;
static Core gateway_core = {&world, GATEWAY};
static Core backend_core = {&world, BACKEND};

static uint32_t op_tick(void *ctx) { return ((Core *)ctx)->world->now++; }
static void op_refresh(void *ctx);
static int op_taken(void *ctx, uint32_t channel) { return ((Core *)ctx)->world->owner[channel] != -1; }
static int op_take(void *ctx, uint32_t channel)
{
    Core *c = (Core *)ctx;
    if (c->world->owner[channel] != -1) return 0;
    c->world->owner[channel] = c->core;
    return 1;
}
static void op_release(void *ctx, uint32_t channel)
{
    Core *c = (Core *)ctx;
    if (c->world->owner[channel] == c->core) c->world->owner[channel] = -1;
}
static void op_barrier(void *ctx) { (void)ctx; }

static const IpcOps OPS = {op_tick, op_refresh, op_taken, op_take, op_release, op_barrier};

/* the two cores run side by side: whenever one waits, the half of the handshake that only the other can do (each releases what it took itself) moves on */
static void op_refresh(void *ctx)
{
    (void)ctx;
    Ipc_Pump(&OPS, &gateway_core, IPC_ROLE_GATEWAY);
    Ipc_Pump(&OPS, &backend_core, IPC_ROLE_BACKEND);
}

static void reset_world(void)
{
    memset(&mailbox, 0, sizeof mailbox);
    world.now = 0;
    for (int i = 0; i < IPC_HSEM_CHANNELS; i++) world.owner[i] = -1;
}

typedef struct {
    int mode; /* 0 answers, 1 refuses, 2 answers with a length that does not fit */
    unsigned calls;
    uint8_t type, dlc, payload[8];
    void *ctx_seen;
} Handler;

static int on_command(void *ctx, uint8_t type, const uint8_t *payload, uint8_t dlc, IpcServerReply *reply)
{
    Handler *h = (Handler *)ctx;
    h->calls++;
    h->type = type;
    h->dlc = dlc;
    memcpy(h->payload, payload, 8);
    if (h->mode == 1) return 0;
    reply->type = 0x09;
    reply->dlc = h->mode == 2 ? 9u : 2u;
    reply->payload[0] = 0x11;
    reply->payload[1] = type;
    return 1;
}

static unsigned faults;
static IpcStatus last_fault;
static void on_fault(void *ctx, IpcStatus why)
{
    (void)ctx;
    faults++;
    last_fault = why;
}

/* what the gateway does: post a command, let the server step, then take the answer */
static IpcStatus ask(IpcServer_t *s, uint8_t *sequence, uint8_t type, const uint8_t *data, uint8_t dlc, IpcMessage *answer)
{
    const IpcStatus posted = Ipc_PostCommand(&OPS, &gateway_core, &mailbox, sequence, type, data, dlc);
    if (posted != IPC_OK) return posted;
    (void)IpcServer_Step(s);
    return Ipc_TakeResponse(&OPS, &gateway_core, &mailbox, answer);
}

static void test_init_refuses_what_is_missing(void)
{
    IpcServer_t s;
    Handler h;
    memset(&h, 0, sizeof h);
    reset_world();
    CHECK(!IpcServer_Init(NULL, &OPS, &backend_core, &mailbox, on_command, on_fault, &h), "no server");
    CHECK(!IpcServer_Init(&s, NULL, &backend_core, &mailbox, on_command, on_fault, &h), "no operations");
    CHECK(!IpcServer_Init(&s, &OPS, &backend_core, NULL, on_command, on_fault, &h), "no mailbox");
    CHECK(!IpcServer_Init(&s, &OPS, &backend_core, &mailbox, NULL, on_fault, &h), "no handler");
    CHECK(IpcServer_Init(&s, &OPS, &backend_core, &mailbox, on_command, NULL, &h), "no fault callback is allowed");
    CHECK(s.counters.commands == 0 && s.counters.answered == 0 && s.resp_sequence == 0, "starts at zero");
}

static void test_nothing_posted(void)
{
    IpcServer_t s;
    Handler h;
    memset(&h, 0, sizeof h);
    reset_world();
    CHECK(IpcServer_Init(&s, &OPS, &backend_core, &mailbox, on_command, on_fault, &h), "init");
    CHECK(IpcServer_Step(&s) == 0, "nothing is taken when nothing is posted");
    CHECK(h.calls == 0 && s.counters.commands == 0, "the handler is not called");
}

static void test_a_command_is_answered(void)
{
    IpcServer_t s;
    Handler h;
    IpcMessage answer;
    uint8_t sequence = 0;
    const uint8_t data[3] = {7, 8, 9};
    memset(&h, 0, sizeof h);
    reset_world();
    faults = 0;
    CHECK(IpcServer_Init(&s, &OPS, &backend_core, &mailbox, on_command, on_fault, &h), "init");
    CHECK(ask(&s, &sequence, 0x08, data, 3, &answer) == IPC_OK, "the answer arrives");
    CHECK(h.calls == 1 && h.type == 0x08 && h.dlc == 3 && h.payload[0] == 7 && h.payload[2] == 9 && h.payload[3] == 0, "the handler got the type, the length and the payload");
    CHECK(answer.frame_type == 0x09 && answer.dlc == 2 && answer.payload[0] == 0x11 && answer.payload[1] == 0x08, "the answer is the one of the handler");
    CHECK(s.counters.commands == 1 && s.counters.answered == 1 && s.counters.refused == 0 && faults == 0, "counted, no fault");
    CHECK(ask(&s, &sequence, 0x0B, NULL, 0, &answer) == IPC_OK && answer.payload[1] == 0x0B && s.counters.answered == 2, "a second command goes the same way");
    CHECK(s.resp_sequence == 2, "the sequence of the answers moves");
}

static void test_a_refused_command_gets_status_error(void)
{
    IpcServer_t s;
    Handler h;
    IpcMessage answer;
    uint8_t sequence = 0;
    memset(&h, 0, sizeof h);
    reset_world();
    faults = 0;
    h.mode = 1;
    CHECK(IpcServer_Init(&s, &OPS, &backend_core, &mailbox, on_command, on_fault, &h), "init");
    CHECK(ask(&s, &sequence, 0x77, NULL, 0, &answer) == IPC_OK, "an answer arrives, never silence");
    CHECK(answer.frame_type == IPCSRV_FRAME_STATUS && answer.dlc == 1 && answer.payload[0] == IPCSRV_STATUS_ERROR, "STATUS_ERROR");
    CHECK(s.counters.refused == 1 && s.counters.answered == 1 && faults == 0, "counted as refused, and it is not a fault of the mailbox");

    h.mode = 2; /* a length that does not fit in the frame is refused too */
    CHECK(ask(&s, &sequence, 0x78, NULL, 0, &answer) == IPC_OK && answer.frame_type == IPCSRV_FRAME_STATUS && answer.payload[0] == IPCSRV_STATUS_ERROR, "an oversized answer becomes STATUS_ERROR");
    CHECK(s.counters.refused == 2, "counted");
}

static void test_a_length_above_eight_is_clamped(void)
{
    IpcServer_t s;
    Handler h;
    IpcMessage answer;
    uint8_t sequence = 0;
    uint8_t data[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    memset(&h, 0, sizeof h);
    reset_world();
    CHECK(IpcServer_Init(&s, &OPS, &backend_core, &mailbox, on_command, on_fault, &h), "init");
    CHECK(Ipc_PostCommand(&OPS, &gateway_core, &mailbox, &sequence, 0x02, data, 8) == IPC_OK, "post");
    mailbox.cmd.dlc = 15; /* a frame that says more than it can carry (the seal is not re-made: use a build that accepts unsealed frames) */
    mailbox.cmd._reserved[3] = 0;
    CHECK(IpcServer_Step(&s) == 1, "taken");
    CHECK(h.dlc == 8, "the length is clamped to 8");
    CHECK(Ipc_TakeResponse(&OPS, &gateway_core, &mailbox, &answer) == IPC_OK, "answered");
}

static void test_a_damaged_command_fails_closed(void)
{
    IpcServer_t s;
    Handler h;
    IpcMessage answer;
    uint8_t sequence = 0;
    const uint8_t data[2] = {1, 2};
    memset(&h, 0, sizeof h);
    reset_world();
    faults = 0;
    CHECK(IpcServer_Init(&s, &OPS, &backend_core, &mailbox, on_command, on_fault, &h), "init");
    CHECK(Ipc_PostCommand(&OPS, &gateway_core, &mailbox, &sequence, 0x08, data, 2) == IPC_OK, "post");
    mailbox.cmd.payload[1] ^= 0x40; /* the seal no longer matches */
    CHECK(IpcServer_Step(&s) == 1, "taken");
    CHECK(h.calls == 0, "the handler never sees a damaged command");
    CHECK(s.counters.damaged == 1 && s.counters.commands == 0, "counted as damaged");
    CHECK(faults == 1 && last_fault == IPC_DAMAGED, "the application is told");
    CHECK(Ipc_TakeResponse(&OPS, &gateway_core, &mailbox, &answer) == IPC_OK && answer.frame_type == IPCSRV_FRAME_STATUS && answer.payload[0] == IPCSRV_STATUS_ERROR, "the gateway gets STATUS_ERROR at once");

    /* with no callback a damaged command is still dropped and answered */
    IpcServer_t quiet;
    reset_world();
    sequence = 0;
    CHECK(IpcServer_Init(&quiet, &OPS, &backend_core, &mailbox, on_command, NULL, &h), "init without a callback");
    CHECK(Ipc_PostCommand(&OPS, &gateway_core, &mailbox, &sequence, 0x08, data, 2) == IPC_OK, "post");
    mailbox.cmd.payload[0] ^= 0x01;
    CHECK(IpcServer_Step(&quiet) == 1 && quiet.counters.damaged == 1, "dropped");
    CHECK(Ipc_TakeResponse(&OPS, &gateway_core, &mailbox, &answer) == IPC_OK && answer.payload[0] == IPCSRV_STATUS_ERROR, "answered");
}

static void test_an_answer_that_cannot_be_posted_is_a_fault(void)
{
    IpcServer_t s;
    Handler h;
    uint8_t sequence = 0;
    memset(&h, 0, sizeof h);
    reset_world();
    faults = 0;
    CHECK(IpcServer_Init(&s, &OPS, &backend_core, &mailbox, on_command, on_fault, &h), "init");
    CHECK(Ipc_PostCommand(&OPS, &gateway_core, &mailbox, &sequence, 0x08, NULL, 0) == IPC_OK, "post");
    world.owner[IPC_HSEM_RESP_ID] = GATEWAY; /* the answer channel is not free and stays so */
    CHECK(IpcServer_Step(&s) == 1, "taken");
    CHECK(s.counters.post_failed == 1 && s.counters.answered == 0, "the failed post is counted");
    CHECK(faults == 1 && last_fault == IPC_BUSY, "and reported");

    /* with no callback the failure is only counted */
    IpcServer_t quiet;
    reset_world();
    sequence = 0;
    CHECK(IpcServer_Init(&quiet, &OPS, &backend_core, &mailbox, on_command, NULL, &h), "init without a callback");
    CHECK(Ipc_PostCommand(&OPS, &gateway_core, &mailbox, &sequence, 0x08, NULL, 0) == IPC_OK, "post");
    world.owner[IPC_HSEM_RESP_ID] = GATEWAY;
    CHECK(IpcServer_Step(&quiet) == 1 && quiet.counters.post_failed == 1, "counted");
}

int main(void)
{
    test_init_refuses_what_is_missing();
    test_nothing_posted();
    test_a_command_is_answered();
    test_a_refused_command_gets_status_error();
    test_a_length_above_eight_is_clamped();
    test_a_damaged_command_fails_closed();
    test_an_answer_that_cannot_be_posted_is_a_fault();
    if (failures) {
        printf("ipc_server: %d failure(s)\n", failures);
        return 1;
    }
    printf("ipc_server host logic tests passed\n");
    return 0;
}
