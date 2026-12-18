/* =============================================================================
 * HYDRA-UMC Firmware - host test of estop_link.h (who sends the stop frames on 0x001 when the CM7 owns FDCAN1: the CM4 decides, the CM7 emits, over two channels)
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * The mailbox is the double of test_ipc_link.c. The CM4 is the real server of ipc_server.h with the real stop source of estop_link.h; the CM7 is the real emitter with the real query over the
 * mailbox. The line between the cores is a function that follows the stop source (as the pin does on the board) or is forced low or high; the bus is a function that records the frames. The
 * property checked at every frame sent, in every scenario: an ALIVE that says "not tripped" never leaves while the emitter is not letting the stack run, and a RELEASE never leaves while it
 * is not either. The scenarios fail one thing at a time: the line, the CM4 that does not answer, a damaged command, a damaged answer, an answer that is frozen, late, refused or does not
 * check, a frame that cannot be sent, a release that no board confirms. Nothing here touches a semaphore, shared memory or a bus.
 */
#include <stdio.h>
#include <string.h>
#include "estop_link.h"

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
static uint32_t backend_tick_step = 1;

static uint32_t op_tick(void *ctx)
{
    Core *c = (Core *)ctx;
    const uint32_t value = c->world->now;
    c->world->now += (c->core == GATEWAY) ? 1u : backend_tick_step;
    return value;
}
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

/* ---- the CM4 ---- */
static EstopSource_t source;
static IpcServer_t server;
static int server_dead, refuse_all, corrupt_reply, damage_command, damage_answer; /* damage_answer: 1 once, 2 always */
static uint16_t frozen_seq;
static int late_mode, late_state;
static uint8_t late_echo, late_sequence;

static int backend_handler(void *ctx, uint8_t type, const uint8_t *payload, uint8_t dlc, IpcServerReply *reply)
{
    if (refuse_all) return 0;
    const int ok = EstopSource_Handle(ctx, type, payload, dlc, reply);
    if (ok && reply->type == ESTOPLINK_CMD_REPLY) {
        if (frozen_seq) {
            EstopReply r;
            CHECK(EstopLink_DecodeReply(reply->payload, 8, &r), "the reply of the source decodes");
            r.seq = frozen_seq;
            EstopLink_EncodeReply(reply->payload, &r);
        }
        if (corrupt_reply) reply->payload[7] ^= 0x01;
    }
    return ok;
}

/* an answer to an older query first, then the right one, as a CM4 that was slow would give */
static void late_responder(void)
{
    if (late_state == 0) {
        IpcMessage command;
        EstopQuery q;
        IpcServerReply stale;
        if (Ipc_TakeCommand(&OPS, &backend_core, &mailbox, &command) != IPC_OK) return;
        if (!EstopLink_DecodeQuery(command.payload, command.dlc, &q)) return;
        late_echo = q.number;
        EstopSource_BuildReply(&source, (uint8_t)(q.number + 1u), &stale);
        (void)Ipc_PostResponse(&OPS, &backend_core, &mailbox, &late_sequence, stale.type, stale.payload, stale.dlc);
        late_state = 1;
    } else if (late_state == 1) {
        IpcServerReply good;
        Ipc_Pump(&OPS, &backend_core, IPC_ROLE_BACKEND);
        if (op_taken(&backend_core, IPC_HSEM_RESP_ID) || op_taken(&backend_core, IPC_HSEM_RESP_DONE_ID)) return;
        EstopSource_BuildReply(&source, late_echo, &good);
        (void)Ipc_PostResponse(&OPS, &backend_core, &mailbox, &late_sequence, good.type, good.payload, good.dlc);
        late_state = 2;
    }
}

/* the CM4 runs on its own core: whenever the CM7 waits, it moves on (and so does the half of the handshake that only the gateway can do) */
static void op_refresh(void *ctx)
{
    (void)ctx;
    Ipc_Pump(&OPS, &gateway_core, IPC_ROLE_GATEWAY);
    if (late_mode) {
        late_responder();
        return;
    }
    if (server_dead) return;
    if (damage_command && op_taken(&gateway_core, IPC_HSEM_CMD_ID) && !op_taken(&gateway_core, IPC_HSEM_CMD_DONE_ID)) {
        mailbox.cmd.payload[1] ^= 0x40; /* the seal no longer matches */
        damage_command = 0;
    }
    if (IpcServer_Step(&server) && damage_answer) {
        mailbox.resp.payload[1] ^= 0x40;
        if (damage_answer == 1) damage_answer = 0;
    }
}

/* ---- the CM7 ---- */
static EstopEmit_t emit;
static EstopMailboxPort port;
static int line_mode;  /* 0 follows the stop source, 1 stuck low, 2 stuck high */
static int send_ok;
static uint32_t t;
static int ack_slots;

typedef struct { uint8_t kind, detail; uint32_t at; } Sent;
static Sent sent[8192];
static unsigned nsent;

static uint8_t line_op(void *ctx)
{
    (void)ctx;
    if (line_mode == 1) return 0;
    if (line_mode == 2) return 1;
    return EstopSource_Permit(&source);
}

static int send_op(void *ctx, const uint8_t frame[8])
{
    (void)ctx;
    EstopFrame_t f;
    CHECK(Estop_Decode(frame, 8, &f), "every frame sent is well formed");
    if (nsent < sizeof sent / sizeof sent[0]) {
        sent[nsent].kind = f.kind;
        sent[nsent].detail = f.detail;
        sent[nsent].at = t;
        nsent++;
    }
    if (f.kind == ESTOP_KIND_ALIVE && f.detail == ESTOP_ALIVE_OK) {
        CHECK(emit.permit, "an ALIVE that says running only leaves while the stack is permitted");
        CHECK(!emit.brain.tripped || emit.brain.release_state == ESTOP_RELEASE_PENDING, "and only when the stack is not stopped (or a release is going on)");
    }
    if (f.kind == ESTOP_KIND_RELEASE) CHECK(emit.permit, "a RELEASE only leaves while the stack is permitted");
    return send_ok;
}

static unsigned count_since(unsigned from, uint8_t kind, int detail)
{
    unsigned n = 0;
    for (unsigned i = from; i < nsent; i++)
        if (sent[i].kind == kind && (detail < 0 || sent[i].detail == detail)) n++;
    return n;
}

static void run(uint32_t ms)
{
    for (uint32_t i = 0; i < ms; i++) {
        t++;
        if (ack_slots && emit.brain.release_state == ESTOP_RELEASE_PENDING) {
            const uint8_t state[4] = {ESTOP_STATE_READY, emit.brain.epoch, 0, 0};
            EstopEmit_OnSlotState(&emit, 0, state, 4);
        }
        EstopEmit_Step(&emit, t);
    }
}

static void setup(void)
{
    static const EstopEmitOps ops = {EstopLink_QueryMailbox, line_op, send_op};
    memset(&mailbox, 0, sizeof mailbox);
    world.now = 0;
    for (int i = 0; i < IPC_HSEM_CHANNELS; i++) world.owner[i] = -1;
    backend_tick_step = 1;
    server_dead = refuse_all = corrupt_reply = damage_command = damage_answer = 0;
    frozen_seq = 0;
    late_mode = late_state = 0;
    line_mode = 0;
    send_ok = 1;
    ack_slots = 1;
    nsent = 0;
    t = 1000;
    EstopSource_Reset(&source);
    CHECK(IpcServer_Init(&server, &OPS, &backend_core, &mailbox, backend_handler, EstopSource_OnMailboxFault, &source), "server init");
    port.ops = &OPS;
    port.ops_ctx = &gateway_core;
    port.mailbox = &mailbox;
    port.cmd_sequence = 0;
    CHECK(EstopEmit_Init(&emit, &ops, &port, t, ESTOPLINK_POLL_MS_DEFAULT, ESTOPLINK_STALE_MS_DEFAULT), "emitter init");
}

/* a person asked for the release and the board of slot 0 confirmed it: the stack runs */
static void bring_up(void)
{
    setup();
    run(30);
    CHECK(emit.brain.tripped && !emit.permit, "it starts stopped");
    CHECK(EstopSource_RequestRelease(&source, 0x01), "the CM4 takes the request");
    run(120);
    CHECK(!emit.brain.tripped && emit.permit, "the stack runs");
    CHECK(!source.tripped && !source.release_asked, "the CM4 learned that the release was confirmed");
}

/* ---- the frames and the source of the CM4 ---- */

static void test_codecs(void)
{
    uint8_t p[8];
    EstopQuery q = {1, 7, ESTOP_REASON_HARDWARE}, q2;
    EstopReply r = {1, 1, 9, 0x1234, ESTOP_REASON_OPERATOR, 0x0F, 3}, r2;
    EstopLink_EncodeQuery(p, &q);
    CHECK(EstopLink_DecodeQuery(p, 8, &q2) && q2.tripped == 1 && q2.number == 7 && q2.reason == ESTOP_REASON_HARDWARE, "a query goes through");
    CHECK(!EstopLink_DecodeQuery(p, 7, &q2), "a short query is refused");
    p[3] = 1;
    p[7] = EstopLink_Check_(p);
    CHECK(!EstopLink_DecodeQuery(p, 8, &q2), "a query with a reserved byte set is refused");
    EstopLink_EncodeQuery(p, &q);
    p[1] ^= 1;
    CHECK(!EstopLink_DecodeQuery(p, 8, &q2), "a query that does not check is refused");
    q.tripped = 5;
    EstopLink_EncodeQuery(p, &q);
    CHECK(p[0] == 1, "a query that says tripped says 1");
    p[0] = 2;
    p[7] = EstopLink_Check_(p);
    CHECK(!EstopLink_DecodeQuery(p, 8, &q2), "a state other than 0 or 1 is refused");

    EstopLink_EncodeReply(p, &r);
    CHECK(EstopLink_DecodeReply(p, 8, &r2) && r2.permit && r2.release_asked && r2.echo == 9 && r2.seq == 0x1234 && r2.reason == ESTOP_REASON_OPERATOR && r2.mask == 0x0F && r2.release_id == 3,
          "a reply goes through");
    CHECK(!EstopLink_DecodeReply(p, 9, &r2), "a reply of the wrong length is refused");
    p[2] ^= 1;
    CHECK(!EstopLink_DecodeReply(p, 8, &r2), "a reply that does not check is refused");
    r.permit = 0;
    r.release_asked = 0;
    EstopLink_EncodeReply(p, &r);
    CHECK(EstopLink_DecodeReply(p, 8, &r2) && !r2.permit && !r2.release_asked, "a reply that says stopped");
    p[0] = 0x04;
    p[7] = EstopLink_Check_(p);
    CHECK(!EstopLink_DecodeReply(p, 8, &r2), "an unknown flag is refused");
    p[0] = 0x01;
    p[4] = 0x55;
    p[7] = EstopLink_Check_(p);
    CHECK(!EstopLink_DecodeReply(p, 8, &r2), "an unknown reason is refused");
}

static void test_the_source(void)
{
    EstopSource_t s;
    IpcServerReply reply;
    EstopReply r;
    uint8_t q[8], rel[2];
    EstopQuery query = {1, 4, ESTOP_REASON_OPERATOR};

    EstopSource_Reset(&s);
    CHECK(s.tripped && !EstopSource_Permit(&s) && s.reason == ESTOP_REASON_UNSPECIFIED, "power-up is stopped and the line is low");
    CHECK(EstopSource_RequestRelease(&s, 1), "a stopped source takes a release request");
    CHECK(EstopSource_Permit(&s), "a release going on lets the line go high");
    CHECK(EstopSource_RequestRelease(&s, 3) && s.release_id == 2, "asking again gives a new id");
    EstopSource_Trip(&s, 0x55);
    CHECK(s.tripped && !s.release_asked && s.reason == ESTOP_REASON_UNSPECIFIED && !EstopSource_Permit(&s), "a stop cancels the release; an unknown reason is UNSPECIFIED");
    s.tripped = 0;
    CHECK(!EstopSource_RequestRelease(&s, 1), "a source that runs has nothing to release");
    EstopSource_Trip(&s, ESTOP_REASON_OPERATOR);
    CHECK(s.reason == ESTOP_REASON_OPERATOR && s.trips == 2, "the reason is kept");

    EstopSource_Reset(&s);
    EstopLink_EncodeQuery(q, &query);
    CHECK(EstopSource_Handle(&s, ESTOPLINK_CMD_QUERY, q, 8, &reply) && reply.type == ESTOPLINK_CMD_REPLY && reply.dlc == 8, "a query is answered");
    CHECK(EstopLink_DecodeReply(reply.payload, 8, &r) && r.echo == 4 && r.seq == 1 && !r.permit, "with its own number and the counter");
    CHECK(EstopSource_Handle(&s, ESTOPLINK_CMD_QUERY, q, 8, &reply) && EstopLink_DecodeReply(reply.payload, 8, &r) && r.seq == 2, "the counter moves");
    CHECK(s.queries == 2, "counted");

    /* a stack that runs while this core says stopped does not make this core run */
    query.tripped = 0;
    EstopLink_EncodeQuery(q, &query);
    CHECK(EstopSource_Handle(&s, ESTOPLINK_CMD_QUERY, q, 8, &reply) && s.tripped, "a CM7 that runs does not release the CM4");
    /* a stack stopped by the CM7 stops a source that ran */
    s.tripped = 0;
    query.tripped = 1;
    query.reason = ESTOP_REASON_BUS_FAULT;
    EstopLink_EncodeQuery(q, &query);
    CHECK(EstopSource_Handle(&s, ESTOPLINK_CMD_QUERY, q, 8, &reply) && s.tripped && s.reason == ESTOP_REASON_BUS_FAULT, "a stop of the CM7 is taken by the CM4");
    /* the release is confirmed by a query that says the stack runs */
    CHECK(EstopSource_RequestRelease(&s, 1), "release");
    CHECK(EstopSource_Handle(&s, ESTOPLINK_CMD_QUERY, q, 8, &reply) && s.tripped && s.release_asked, "a query that still says stopped leaves it going on");
    query.tripped = 0;
    EstopLink_EncodeQuery(q, &query);
    CHECK(EstopSource_Handle(&s, ESTOPLINK_CMD_QUERY, q, 8, &reply) && !s.tripped && !s.release_asked && EstopSource_Permit(&s), "and a query that says running ends it");

    /* a query that is not well formed is a stop */
    q[7] ^= 1;
    CHECK(!EstopSource_Handle(&s, ESTOPLINK_CMD_QUERY, q, 8, &reply) && s.tripped && s.refused == 1, "a malformed query stops the source and is refused");

    /* the commands of the host */
    EstopSource_Reset(&s);
    s.tripped = 0;
    uint8_t reason = ESTOP_REASON_SAFETY_ZONE;
    CHECK(EstopSource_Handle(&s, ESTOPLINK_CMD_TRIP, &reason, 1, &reply) && s.tripped && s.reason == ESTOP_REASON_SAFETY_ZONE, "a TRIP command stops it with its reason");
    s.tripped = 0;
    reason = 0x55;
    CHECK(EstopSource_Handle(&s, ESTOPLINK_CMD_TRIP, &reason, 1, &reply) && s.tripped && s.reason == ESTOP_REASON_UNSPECIFIED, "a TRIP with a reason that is not known is a TRIP");
    s.tripped = 0;
    CHECK(EstopSource_Handle(&s, ESTOPLINK_CMD_TRIP, &reason, 0, &reply) && s.tripped && s.reason == ESTOP_REASON_UNSPECIFIED, "a TRIP with no payload is a TRIP");
    rel[0] = 0x05;
    rel[1] = 0xFA;
    CHECK(EstopSource_Handle(&s, ESTOPLINK_CMD_RELEASE, rel, 2, &reply) && s.release_asked && s.mask == 0x05, "a RELEASE command asks for the release");
    CHECK(EstopLink_DecodeReply(reply.payload, 8, &r) && r.release_asked && r.mask == 0x05, "and the reply says so");
    rel[1] = 0xFB;
    CHECK(!EstopSource_Handle(&s, ESTOPLINK_CMD_RELEASE, rel, 2, &reply) && s.refused == 1, "a RELEASE that is not well formed is refused, not a stop");
    CHECK(!EstopSource_Handle(&s, ESTOPLINK_CMD_RELEASE, rel, 1, &reply), "a RELEASE with no complement is refused");
    EstopSource_Reset(&s);
    s.tripped = 0;
    rel[1] = 0xFA;
    CHECK(EstopSource_Handle(&s, ESTOPLINK_CMD_RELEASE, rel, 2, &reply) && !s.release_asked, "a RELEASE to a running source does nothing");
    CHECK(!EstopSource_Handle(&s, 0x08, rel, 2, &reply), "another command is not known");
    EstopSource_OnMailboxFault(&s, IPC_DAMAGED);
    CHECK(s.tripped && s.reason == ESTOP_REASON_CONTROLLER, "a fault of the mailbox stops the source");
}

static void test_the_emitter_refuses_what_it_cannot_run(void)
{
    EstopEmit_t e;
    const EstopEmitOps ok = {EstopLink_QueryMailbox, line_op, send_op};
    EstopEmitOps ops = ok;
    CHECK(!EstopEmit_Init(NULL, &ok, NULL, 0, 10, 40), "no emitter");
    CHECK(!EstopEmit_Init(&e, NULL, NULL, 0, 10, 40), "no operations");
    ops.query = NULL;
    CHECK(!EstopEmit_Init(&e, &ops, NULL, 0, 10, 40), "no query");
    ops = ok;
    ops.line = NULL;
    CHECK(!EstopEmit_Init(&e, &ops, NULL, 0, 10, 40), "no line");
    ops = ok;
    ops.send = NULL;
    CHECK(!EstopEmit_Init(&e, &ops, NULL, 0, 10, 40), "no send");
    CHECK(!EstopEmit_Init(&e, &ok, NULL, 0, 0, 40), "a poll of 0 ms");
    CHECK(!EstopEmit_Init(&e, &ok, NULL, 0, ESTOPLINK_POLL_MS_MAX + 1u, ESTOPLINK_STALE_MS_MAX), "a poll above the limit");
    CHECK(!EstopEmit_Init(&e, &ok, NULL, 0, 10, 9), "a freshness shorter than the poll");
    CHECK(!EstopEmit_Init(&e, &ok, NULL, 0, 10, ESTOPLINK_STALE_MS_MAX + 1u), "a freshness that outlives the heartbeat of the boards");
    CHECK(EstopEmit_Init(&e, &ok, NULL, 5, 1, ESTOPLINK_STALE_MS_MAX), "the limits themselves are accepted");
    CHECK(e.brain.tripped && !e.permit, "it starts stopped");
}

/* ---- the scenarios ---- */

static void test_power_up_stays_stopped(void)
{
    setup();
    run(100);
    CHECK(emit.brain.tripped && !emit.permit, "stopped");
    CHECK(count_since(0, ESTOP_KIND_TRIP, -1) >= 15, "TRIP goes out every few milliseconds");
    CHECK(count_since(0, ESTOP_KIND_ALIVE, ESTOP_ALIVE_TRIPPED) >= 3, "and ALIVE says tripped");
    CHECK(count_since(0, ESTOP_KIND_ALIVE, ESTOP_ALIVE_OK) == 0 && count_since(0, ESTOP_KIND_RELEASE, -1) == 0, "no ALIVE running and no RELEASE");
    CHECK(emit.counters.polls >= 9 && emit.counters.poll_failures == 0, "the CM4 answers every poll");
}

static void test_a_release_both_channels_agree_to(void)
{
    bring_up();
    CHECK(emit.counters.releases_started == 1, "one release");
    CHECK(count_since(0, ESTOP_KIND_RELEASE, -1) >= 1, "RELEASE frames went out");
    const unsigned from = nsent;
    run(200);
    CHECK(emit.brain.tripped == 0 && emit.permit, "it keeps running");
    CHECK(count_since(from, ESTOP_KIND_ALIVE, ESTOP_ALIVE_OK) >= 9, "ALIVE says running every 20 ms");
    CHECK(count_since(from, ESTOP_KIND_TRIP, -1) == 0, "and no TRIP");
    CHECK(emit.counters.forced_trips == 0, "nothing stopped it");
}

static void test_the_line_going_low_stops_the_stack(void)
{
    bring_up();
    const unsigned from = nsent;
    line_mode = 1;
    run(1);
    CHECK(emit.brain.tripped && !emit.permit, "stopped within one step");
    CHECK(emit.brain.reason == ESTOPLINK_REASON_LINE_DISAGREES && emit.counters.mismatched_line >= 1 && emit.counters.forced_trips == 1, "for the reason of a line that disagrees");
    CHECK(count_since(from, ESTOP_KIND_TRIP, -1) >= 1, "a TRIP went out at once");
    line_mode = 0;
    const unsigned after = nsent;
    run(300);
    CHECK(emit.brain.tripped, "the line coming back releases nothing");
    CHECK(count_since(after, ESTOP_KIND_ALIVE, ESTOP_ALIVE_OK) == 0 && count_since(after, ESTOP_KIND_RELEASE, -1) == 0, "no ALIVE running and no RELEASE");
    CHECK(emit.counters.releases_started == 1, "no new release");
}

static void test_a_line_stuck_high_does_not_let_a_stopped_cm4_run(void)
{
    setup();
    line_mode = 2;
    run(150);
    CHECK(emit.brain.tripped && !emit.permit, "the mailbox says stopped");
    CHECK(count_since(0, ESTOP_KIND_ALIVE, ESTOP_ALIVE_OK) == 0, "no ALIVE running");
    CHECK(EstopSource_RequestRelease(&source, 0), "a release is asked for");
    line_mode = 1;
    run(100);
    CHECK(emit.brain.tripped && count_since(0, ESTOP_KIND_RELEASE, -1) == 0, "a line stuck low does not let the release start");
}

static void test_a_cm4_that_does_not_answer_stops_the_stack(void)
{
    bring_up();
    server_dead = 1;
    run(20);
    CHECK(!emit.brain.tripped, "within the freshness the answer of before counts");
    run(60);
    CHECK(emit.brain.tripped && !emit.permit, "after it the stack is stopped");
    CHECK(emit.brain.reason == ESTOPLINK_REASON_MAILBOX_LOST && emit.counters.poll_failures >= 1, "for the reason of a lost mailbox");
    /* the CM4 is back: it takes the stop of the CM7 and nothing runs by itself */
    server_dead = 0;
    (void)IpcServer_Step(&server);
    IpcMessage drop;
    (void)Ipc_TakeResponse(&OPS, &gateway_core, &mailbox, &drop);
    const unsigned from = nsent;
    run(100);
    CHECK(emit.brain.tripped && source.tripped && source.reason == ESTOPLINK_REASON_MAILBOX_LOST, "the CM4 took the stop");
    CHECK(count_since(from, ESTOP_KIND_ALIVE, ESTOP_ALIVE_OK) == 0, "no ALIVE running");
    CHECK(EstopSource_RequestRelease(&source, 0x01), "and now it can be released");
    run(150);
    CHECK(!emit.brain.tripped && emit.permit, "which runs the stack again");
}

static void test_a_damaged_answer(void)
{
    bring_up();
    damage_answer = 1;
    run(100);
    CHECK(!emit.brain.tripped && emit.counters.poll_failures == 1, "one damaged answer is one failed poll and the freshness holds");
    damage_answer = 2;
    run(100);
    CHECK(emit.brain.tripped && emit.brain.reason == ESTOPLINK_REASON_MAILBOX_LOST, "answers that always come damaged stop the stack");
}

static void test_a_damaged_command_stops_both(void)
{
    bring_up();
    damage_command = 1;
    run(30);
    CHECK(source.tripped && source.reason == ESTOP_REASON_CONTROLLER, "the CM4 stops what it keeps");
    CHECK(emit.brain.tripped && !emit.permit, "and so does the CM7");
    CHECK(server.counters.damaged == 1, "counted by the server");
}

static void test_a_frozen_answer_stops_the_stack_and_a_restart_resyncs(void)
{
    bring_up();
    frozen_seq = 30000;
    run(100);
    CHECK(emit.brain.tripped && emit.brain.reason == ESTOPLINK_REASON_MAILBOX_LOST, "an answer whose counter does not move stops the stack");
    CHECK(emit.counters.stale_counter >= 1, "counted");
    run(200);
    CHECK(emit.counters.resyncs >= 1, "while stopped, a run of such answers is taken as the new baseline");
    frozen_seq = 0;
    run(100);
    CHECK(emit.brain.tripped, "and nothing was released by it");
}

static void test_a_late_answer_is_dropped(void)
{
    setup();
    late_mode = 1;
    backend_tick_step = 0;
    run(1);
    CHECK(late_state == 2, "the stale answer came first and the right one after it");
    CHECK(emit.counters.polls == 1 && emit.counters.poll_failures == 0 && emit.have_good, "the poll got the right answer");
}

static void test_an_answer_that_is_not_ours_is_no_answer(void)
{
    setup();
    refuse_all = 1;
    run(60);
    CHECK(emit.counters.poll_failures >= 5 && !emit.have_good, "STATUS_ERROR in place of the reply is a failed poll");
    refuse_all = 0;
    corrupt_reply = 1;
    run(60);
    CHECK(emit.counters.poll_failures >= 10 && !emit.have_good, "a reply that does not check is a failed poll");
    corrupt_reply = 0;
    run(30);
    CHECK(emit.have_good, "and an honest one is an answer");
}

static void test_commands_of_the_host(void)
{
    bring_up();
    IpcMessage answer;
    uint8_t sequence = 0;
    uint8_t reason = ESTOP_REASON_SAFETY_ZONE;
    CHECK(Ipc_PostCommand(&OPS, &gateway_core, &mailbox, &sequence, ESTOPLINK_CMD_TRIP, &reason, 1) == IPC_OK, "a TRIP command is posted");
    CHECK(Ipc_WaitResponse(&OPS, &gateway_core, &mailbox, &answer) == IPC_OK && answer.frame_type == ESTOPLINK_CMD_REPLY, "and answered with the state");
    run(25);
    CHECK(emit.brain.tripped && emit.brain.reason == ESTOP_REASON_SAFETY_ZONE, "the CM7 stops the stack with the reason of the CM4");
    const uint8_t bad[2] = {0x01, 0x01};
    CHECK(Ipc_PostCommand(&OPS, &gateway_core, &mailbox, &sequence, ESTOPLINK_CMD_RELEASE, bad, 2) == IPC_OK, "a RELEASE that is not well formed is posted");
    CHECK(Ipc_WaitResponse(&OPS, &gateway_core, &mailbox, &answer) == IPC_OK && answer.frame_type == IPCSRV_FRAME_STATUS && answer.payload[0] == IPCSRV_STATUS_ERROR, "and refused");
    run(150);
    CHECK(emit.brain.tripped && emit.counters.releases_started == 1, "nothing was released");
    const uint8_t good[2] = {0x01, 0xFE};
    CHECK(Ipc_PostCommand(&OPS, &gateway_core, &mailbox, &sequence, ESTOPLINK_CMD_RELEASE, good, 2) == IPC_OK, "a RELEASE is posted");
    CHECK(Ipc_WaitResponse(&OPS, &gateway_core, &mailbox, &answer) == IPC_OK && answer.frame_type == ESTOPLINK_CMD_REPLY, "and answered");
    run(150);
    CHECK(!emit.brain.tripped && emit.permit && emit.counters.releases_started == 2, "the stack runs again after a second release");
}

static void test_a_release_that_no_board_confirms_is_not_repeated(void)
{
    setup();
    ack_slots = 0;
    run(30);
    CHECK(EstopSource_RequestRelease(&source, 0x01), "ask");
    run(100);
    CHECK(emit.brain.release_state == ESTOP_RELEASE_PENDING && emit.permit, "the release is going on");
    run(600);
    CHECK(emit.brain.release_state == ESTOP_RELEASE_FAILED && emit.brain.tripped, "no board confirmed it: it failed and the stack stays stopped");
    CHECK(emit.brain.missing_mask == 0x01, "with the board that did not answer named");
    CHECK(emit.counters.releases_started == 1, "it is not asked for again by itself");
    run(200);
    CHECK(emit.counters.releases_started == 1, "not even after a while");
    CHECK(EstopSource_RequestRelease(&source, 0x01), "a person asks again");
    run(30);
    CHECK(emit.counters.releases_started == 2, "and that is a new release");
}

static void test_a_stop_during_a_release_cancels_it(void)
{
    setup();
    ack_slots = 0;
    run(30);
    CHECK(EstopSource_RequestRelease(&source, 0x01), "ask");
    run(40);
    CHECK(emit.brain.release_state == ESTOP_RELEASE_PENDING, "going on");
    line_mode = 1;
    run(1);
    CHECK(emit.brain.release_state == ESTOP_RELEASE_NONE && emit.brain.tripped && !emit.permit, "the line going low cancels it");
}

static void test_a_stop_the_cm7_is_asked_for_goes_out_in_the_same_step(void)
{
    bring_up();
    const unsigned before = nsent;
    EstopEmit_RequestTrip(&emit, t, ESTOP_REASON_OPERATOR);
    CHECK(emit.brain.tripped && emit.counters.requested_trips == 1u, "the stack is stopped at once and the request counted");
    CHECK(count_since(before, ESTOP_KIND_TRIP, -1) == 0, "nothing is put on the bus by the request itself");
    run(1);
    CHECK(count_since(before, ESTOP_KIND_TRIP, ESTOP_REASON_OPERATOR) >= 1, "the TRIP with the reason of the operator leaves in the next step, with no poll of the CM4 in the way");
    run(30);
    CHECK(source.tripped && source.reason == ESTOP_REASON_OPERATOR, "the CM4 learns it from the next query and takes the stop too");
    CHECK(emit.brain.tripped && !emit.permit, "the stack stays stopped, and now the CM4 and the line say so too");
    run(200);
    CHECK(emit.brain.tripped, "and it stays stopped");
}

static void test_a_requested_stop_with_an_unknown_reason_is_unspecified(void)
{
    bring_up();
    const unsigned before = nsent;
    EstopEmit_RequestTrip(&emit, t, 0x55u);
    run(1);
    CHECK(count_since(before, ESTOP_KIND_TRIP, ESTOP_REASON_UNSPECIFIED) >= 1 && count_since(before, ESTOP_KIND_TRIP, 0x55) == 0, "a reason that is not known goes out as unspecified: a stop is never refused");
}

static void test_a_requested_stop_cancels_a_release_that_is_going_on(void)
{
    setup();
    ack_slots = 0;
    run(30);
    CHECK(EstopSource_RequestRelease(&source, 0x01), "ask");
    run(40);
    CHECK(emit.brain.release_state == ESTOP_RELEASE_PENDING, "going on");
    EstopEmit_RequestTrip(&emit, t, ESTOP_REASON_OPERATOR);
    CHECK(emit.brain.release_state == ESTOP_RELEASE_NONE && emit.brain.tripped, "the stop of the display cancels the release");
}

static void test_frames_that_cannot_be_sent(void)
{
    bring_up();
    send_ok = 0;
    line_mode = 1;
    run(50);
    CHECK(emit.brain.tripped && emit.counters.send_failures >= 5, "a bus that takes nothing leaves the stack stopped and the failures counted");
}

static void test_what_the_brain_hears_on_the_bus(void)
{
    bring_up();
    uint8_t frame[8];
    const uint8_t state[4] = {ESTOP_STATE_READY, 0, 0, 0};
    Estop_Encode(frame, ESTOP_KIND_TRIP, ESTOP_REASON_OPERATOR, ESTOP_SOURCE_SLOT_FIRST, 0, 1);
    EstopEmit_OnFrame(&emit, t, frame, 8);
    CHECK(emit.brain.tripped, "a TRIP of a board stops the stack");
    const uint8_t acked_before = emit.brain.acked_mask;
    EstopEmit_OnSlotState(&emit, 9, state, 4);
    CHECK(emit.brain.acked_mask == acked_before, "the state of a slot that does not exist counts for nothing");
    run(300);
    CHECK(emit.brain.tripped, "and the stack stays stopped until a release is asked for");
}

int main(void)
{
    test_codecs();
    test_the_source();
    test_the_emitter_refuses_what_it_cannot_run();
    test_power_up_stays_stopped();
    test_a_release_both_channels_agree_to();
    test_the_line_going_low_stops_the_stack();
    test_a_line_stuck_high_does_not_let_a_stopped_cm4_run();
    test_a_cm4_that_does_not_answer_stops_the_stack();
    test_a_damaged_answer();
    test_a_damaged_command_stops_both();
    test_a_frozen_answer_stops_the_stack_and_a_restart_resyncs();
    test_a_late_answer_is_dropped();
    test_an_answer_that_is_not_ours_is_no_answer();
    test_commands_of_the_host();
    test_a_release_that_no_board_confirms_is_not_repeated();
    test_a_stop_during_a_release_cancels_it();
    test_a_stop_the_cm7_is_asked_for_goes_out_in_the_same_step();
    test_a_requested_stop_with_an_unknown_reason_is_unspecified();
    test_a_requested_stop_cancels_a_release_that_is_going_on();
    test_frames_that_cannot_be_sent();
    test_what_the_brain_hears_on_the_bus();
    if (failures) {
        printf("estop_link: %d failure(s)\n", failures);
        return 1;
    }
    printf("estop_link host logic tests passed\n");
    return 0;
}
