/* =============================================================================
 * HYDRA-UMC Firmware - src/mcu_stm32h757/Common/estop_link.h
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * estop_link.h - who sends the frames of the emergency stop on identifier 0x001 when the CM7 owns FDCAN1 (HAL-free, host-testable).
 *
 * On the H757 board the CM7 owns FDCAN1, so the frames of docs/ESTOP_CAN.md (TRIP while stopped, ALIVE while running, RELEASE) are put on the bus by the CM7. The CM4 keeps the decision
 * about the stop (EstopSource_t) and tells the CM7 through TWO channels that do not share a fault:
 *   - the mailbox: the CM7 asks (query, one frame) and the CM4 answers with its state (reply, one frame), both sealed by the mailbox and checked again by a byte of their own;
 *   - a line (a GPIO driven by the CM4 and read by the CM7): high means "running is permitted", low (or a line that is not driven) means "stopped".
 * The CM7 (EstopEmit_t) lets the stack run only while BOTH say that running is permitted, the answer of the mailbox is fresh (it arrived within `stale_ms`, with a counter that moved) and the
 * two agree. Anything else - a CM4 that does not answer, a frozen or replayed answer, a damaged frame, a line that is low or does not agree - stops the stack: a TRIP goes out at once and
 * every ALIVE says tripped until a release that both channels agree to has been confirmed by every board (the machinery of estop_brain.h, which this file reuses unchanged). A frame
 * that cannot be sent leaves the boards to latch on the silence, which is the same stop. Not a certified safety function and never a replacement for a hardware emergency stop.
 *
 * The CM4 commands and the numbers on the wire (tests/test_ipc_server.py keeps them out of the way of the other frame types):
 *   ESTOPLINK_CMD_QUERY   0x30  CM7 to CM4: tripped (0|1), the number of the query, the reason of the last TRIP the CM7 sent, 4 zero bytes, check
 *   ESTOPLINK_CMD_REPLY   0x31  CM4 to CM7: flags (bit 0 permit, bit 1 release asked), the number of the query it answers, a counter of 16 bits, reason, slot mask, release id, check
 *   ESTOPLINK_CMD_TRIP    0x32  host to CM4: reason in byte 0 (a frame that is not well formed is a TRIP with reason UNSPECIFIED, as on the bus)
 *   ESTOPLINK_CMD_RELEASE 0x33  host to CM4: slot mask in byte 0, its complement in byte 1; only a well-formed frame counts, and only from a stopped CM4
 * Nothing here has run on a board.
 * ============================================================================= */
#ifndef HYDRA_UMC_ESTOP_LINK_H
#define HYDRA_UMC_ESTOP_LINK_H

#include <stdint.h>
#include <string.h>

#include "estop_brain.h"
#include "ipc_link.h"
#include "ipc_server.h"

#define ESTOPLINK_CMD_QUERY 0x30u
#define ESTOPLINK_CMD_REPLY 0x31u
#define ESTOPLINK_CMD_TRIP 0x32u
#define ESTOPLINK_CMD_RELEASE 0x33u

#define ESTOPLINK_CHECK_SALT 0xA5u
#define ESTOPLINK_FLAG_PERMIT 0x01u
#define ESTOPLINK_FLAG_RELEASE 0x02u

/* timing of the CM7: the freshness of the answer has to run out before the boards give up on the heartbeat (ESTOP_ALIVE_TIMEOUT_MS) */
#define ESTOPLINK_POLL_MS_DEFAULT 10u
#define ESTOPLINK_STALE_MS_DEFAULT 40u
#define ESTOPLINK_POLL_MS_MAX 50u
#define ESTOPLINK_STALE_MS_MAX 50u
#define ESTOPLINK_POST_WAIT_MS 2u
#define ESTOPLINK_ANSWER_WAIT_MS 5u
#define ESTOPLINK_FRAMES_PER_STEP 4u
#define ESTOPLINK_RESYNC_AFTER 8u /* answers in a row with a counter that does not move, while the stack is stopped, before the counter is taken as the new baseline */
_Static_assert(ESTOPLINK_STALE_MS_MAX < ESTOP_ALIVE_TIMEOUT_MS, "the answer of the CM4 has to go stale before the boards time out");

/* the reasons the CM7 puts in a TRIP it decides itself */
#define ESTOPLINK_REASON_MAILBOX_LOST ESTOP_REASON_CONTROLLER /* the CM4 does not answer, or what it answered is damaged, frozen or replayed */
#define ESTOPLINK_REASON_LINE_DISAGREES ESTOP_REASON_HARDWARE /* the mailbox says running, the line says stopped */

typedef struct {
    uint8_t tripped;
    uint8_t number;
    uint8_t reason;
} EstopQuery;

typedef struct {
    uint8_t permit;
    uint8_t release_asked;
    uint8_t echo;
    uint16_t seq;
    uint8_t reason;
    uint8_t mask;
    uint8_t release_id;
} EstopReply;

static inline uint8_t EstopLink_Check_(const uint8_t p[8])
{
    uint8_t x = ESTOPLINK_CHECK_SALT;
    for (unsigned i = 0; i < 7u; i++) x = (uint8_t)(x ^ p[i]);
    return x;
}

static inline void EstopLink_EncodeQuery(uint8_t out[8], const EstopQuery *q)
{
    memset(out, 0, 8);
    out[0] = q->tripped ? 1u : 0u;
    out[1] = q->number;
    out[2] = q->reason;
    out[7] = EstopLink_Check_(out);
}

static inline int EstopLink_DecodeQuery(const uint8_t *p, uint8_t dlc, EstopQuery *q)
{
    if (dlc != 8u || p[7] != EstopLink_Check_(p) || p[0] > 1u || p[3] || p[4] || p[5] || p[6]) return 0;
    q->tripped = p[0];
    q->number = p[1];
    q->reason = p[2];
    return 1;
}

static inline void EstopLink_EncodeReply(uint8_t out[8], const EstopReply *r)
{
    out[0] = (uint8_t)((r->permit ? ESTOPLINK_FLAG_PERMIT : 0u) | (r->release_asked ? ESTOPLINK_FLAG_RELEASE : 0u));
    out[1] = r->echo;
    out[2] = (uint8_t)(r->seq & 0xFFu);
    out[3] = (uint8_t)(r->seq >> 8);
    out[4] = r->reason;
    out[5] = r->mask;
    out[6] = r->release_id;
    out[7] = EstopLink_Check_(out);
}

static inline int EstopLink_DecodeReply(const uint8_t *p, uint8_t dlc, EstopReply *r)
{
    if (dlc != 8u || p[7] != EstopLink_Check_(p) || (p[0] & (uint8_t)~(ESTOPLINK_FLAG_PERMIT | ESTOPLINK_FLAG_RELEASE)) || !Estop_ReasonKnown(p[4])) return 0;
    r->permit = (uint8_t)(p[0] & ESTOPLINK_FLAG_PERMIT);
    r->release_asked = (uint8_t)((p[0] & ESTOPLINK_FLAG_RELEASE) ? 1u : 0u);
    r->echo = p[1];
    r->seq = (uint16_t)(p[2] | ((uint16_t)p[3] << 8));
    r->reason = p[4];
    r->mask = p[5];
    r->release_id = p[6];
    return 1;
}

/* ---- the CM4 side: the decision about the stop and the line --------------------------------------------------------------------------------------------------------------------------- */

typedef struct {
    uint8_t tripped;           /* 1 until a release was asked for and the CM7 reports the stack running */
    uint8_t release_asked;
    uint8_t reason;
    uint8_t mask;
    uint8_t release_id;        /* +1 on each release asked for: the CM7 acts once on each */
    uint16_t seq;              /* +1 on each reply: a CM4 that stopped running stops moving it */
    uint32_t trips, queries, refused;
} EstopSource_t;

/* power-up is stopped, as for every node */
static inline void EstopSource_Reset(EstopSource_t *s)
{
    memset(s, 0, sizeof *s);
    s->tripped = 1u;
    s->reason = ESTOP_REASON_UNSPECIFIED;
}

/* 1 when the line is to be driven high: running is permitted, or a release that a person asked for is going on */
static inline uint8_t EstopSource_Permit(const EstopSource_t *s)
{
    return (uint8_t)(!s->tripped || s->release_asked);
}

/* A stop is never refused: it cancels a release that is going on too. */
static inline void EstopSource_Trip(EstopSource_t *s, uint8_t reason)
{
    s->tripped = 1u;
    s->release_asked = 0u;
    s->reason = Estop_ReasonKnown(reason) ? reason : (uint8_t)ESTOP_REASON_UNSPECIFIED;
    s->trips++;
}

/* A person asked, in an authenticated administrative action, to end the stop. 1 when the release started. */
static inline uint8_t EstopSource_RequestRelease(EstopSource_t *s, uint8_t mask)
{
    if (!s->tripped) return 0; /* asking again while one is going on gives a new id, so a stack that stopped again after a release can be released again */
    s->release_asked = 1u;
    s->mask = mask;
    s->release_id = (uint8_t)(s->release_id + 1u);
    return 1;
}

static inline void EstopSource_BuildReply(EstopSource_t *s, uint8_t echo, IpcServerReply *reply)
{
    EstopReply r;
    s->seq = (uint16_t)(s->seq + 1u);
    r.permit = EstopSource_Permit(s);
    r.release_asked = s->release_asked;
    r.echo = echo;
    r.seq = s->seq;
    r.reason = s->reason;
    r.mask = s->mask;
    r.release_id = s->release_id;
    reply->type = ESTOPLINK_CMD_REPLY;
    reply->dlc = 8u;
    EstopLink_EncodeReply(reply->payload, &r);
}

/* The IpcServerHandler of the CM4 for the commands of the stop; any other type is not known (return 0). `ctx` is the EstopSource_t. */
static inline int EstopSource_Handle(void *ctx, uint8_t type, const uint8_t *payload, uint8_t dlc, IpcServerReply *reply)
{
    EstopSource_t *s = (EstopSource_t *)ctx;
    if (type == ESTOPLINK_CMD_QUERY) {
        EstopQuery q;
        if (!EstopLink_DecodeQuery(payload, dlc, &q)) { /* a query that is not well formed is a stop, as every frame of the stop family */
            EstopSource_Trip(s, ESTOP_REASON_UNSPECIFIED);
            s->refused++;
            return 0;
        }
        s->queries++;
        if (s->release_asked && !q.tripped) { /* the CM7 confirmed the release: the stack runs */
            s->release_asked = 0u;
            s->tripped = 0u;
        } else if (q.tripped && !s->tripped) { /* the CM7 stopped the stack (a board, a lost mailbox, a line that disagreed): this core takes the stop too, so a release can be asked for */
            EstopSource_Trip(s, q.reason);
        }
        EstopSource_BuildReply(s, q.number, reply);
        return 1;
    }
    if (type == ESTOPLINK_CMD_TRIP) {
        EstopSource_Trip(s, (dlc >= 1u && Estop_ReasonKnown(payload[0])) ? payload[0] : (uint8_t)ESTOP_REASON_UNSPECIFIED);
        EstopSource_BuildReply(s, 0u, reply);
        return 1;
    }
    if (type == ESTOPLINK_CMD_RELEASE) {
        if (dlc < 2u || payload[1] != (uint8_t)(payload[0] ^ 0xFFu)) {
            s->refused++;
            return 0;
        }
        (void)EstopSource_RequestRelease(s, payload[0]);
        EstopSource_BuildReply(s, 0u, reply);
        return 1;
    }
    return 0;
}

/* the fault of the mailbox seen by the CM4 (a damaged command, an answer that could not be posted): the stack is stopped. `ctx` is the EstopSource_t. */
static inline void EstopSource_OnMailboxFault(void *ctx, IpcStatus why)
{
    (void)why;
    EstopSource_Trip((EstopSource_t *)ctx, ESTOP_REASON_CONTROLLER);
}

/* ---- the CM7 side: the query over the mailbox ------------------------------------------------------------------------------------------------------------------------------------------ */

typedef struct {
    const IpcOps *ops;
    void *ops_ctx;
    IpcMailbox_t *mailbox;
    uint8_t cmd_sequence;
} EstopMailboxPort;

/* The `query` operation of EstopEmitOps over the mailbox of the gateway: posts the query and waits a few milliseconds for the answer that carries its number. An answer of an older
 * query (one that came late) is read and dropped, and the wait goes on. Returns 1 only for a well-formed answer to this query. `ctx` is the EstopMailboxPort. */
static inline int EstopLink_QueryMailbox(void *ctx, const EstopQuery *q, EstopReply *out)
{
    EstopMailboxPort *p = (EstopMailboxPort *)ctx;
    uint8_t data[8];
    EstopLink_EncodeQuery(data, q);
    if (Ipc_Post(p->ops, p->ops_ctx, IPC_ROLE_GATEWAY, &p->mailbox->cmd, IPC_HSEM_CMD_ID, IPC_HSEM_CMD_DONE_ID, &p->cmd_sequence, ESTOPLINK_CMD_QUERY, data, 8u,
                 ESTOPLINK_POST_WAIT_MS) != IPC_OK)
        return 0;
    const uint32_t start = p->ops->tick_ms(p->ops_ctx);
    while ((uint32_t)(p->ops->tick_ms(p->ops_ctx) - start) < ESTOPLINK_ANSWER_WAIT_MS) {
        p->ops->refresh(p->ops_ctx);
        IpcMessage answer;
        const IpcStatus status = Ipc_TakeResponse(p->ops, p->ops_ctx, p->mailbox, &answer);
        if (status == IPC_NONE) continue;
        if (status != IPC_OK || answer.frame_type != ESTOPLINK_CMD_REPLY) return 0; /* a damaged answer, or one that is not ours: no answer */
        EstopReply r;
        if (!EstopLink_DecodeReply(answer.payload, answer.dlc, &r)) return 0;
        if (r.echo != q->number) continue; /* an answer to an older query: drop it and wait for the one of this query */
        *out = r;
        return 1;
    }
    return 0;
}

typedef struct {
    int (*query)(void *ctx, const EstopQuery *q, EstopReply *reply); /* 1 when a well-formed answer to this query came */
    uint8_t (*line)(void *ctx);                                       /* the line from the CM4: 1 = running is permitted */
    int (*send)(void *ctx, const uint8_t frame[8]);                   /* puts the 8 data bytes on identifier 0x001 of FDCAN1: 1 when queued */
} EstopEmitOps;

typedef struct {
    uint32_t polls, poll_failures, stale_counter, resyncs, mismatched_line, forced_trips, frames_sent, send_failures, releases_started, requested_trips;
} EstopEmitCounters;

typedef struct {
    EstopEmitOps ops;
    void *ctx;
    EstopBrain_t brain;
    uint32_t poll_ms, stale_ms, next_poll_ms, last_good_ms;
    uint8_t have_good, have_seq, have_release_id, last_release_id, query_number, stale_run;
    uint16_t last_seq;
    EstopReply last;
    uint8_t permit; /* 1 while the last step let the stack run */
    EstopEmitCounters counters;
} EstopEmit_t;

/* Returns 0 (and touches nothing) when an operation is missing or a time is outside 1..50 ms (the freshness may not be shorter than the poll). */
static inline int EstopEmit_Init(EstopEmit_t *e, const EstopEmitOps *ops, void *ctx, uint32_t now_ms, uint32_t poll_ms, uint32_t stale_ms)
{
    if (!e || !ops || !ops->query || !ops->line || !ops->send) return 0;
    if (poll_ms < 1u || poll_ms > ESTOPLINK_POLL_MS_MAX || stale_ms < poll_ms || stale_ms > ESTOPLINK_STALE_MS_MAX) return 0;
    memset(e, 0, sizeof *e);
    e->ops = *ops;
    e->ctx = ctx;
    e->poll_ms = poll_ms;
    e->stale_ms = stale_ms;
    e->next_poll_ms = now_ms;
    EstopBrain_Reset(&e->brain, now_ms); /* power-up is stopped */
    return 1;
}

/* A stop that the CM7 itself was asked for (the STOP button of the display: UiRuntimeTask_PumpStop hands the request here). It latches the brain at once, so the next EstopEmit_Step puts the TRIP
 * with this reason on the bus without a poll of the CM4 in the way, and the next query tells the CM4 that the stack is stopped, which takes the stop too. A reason that is not one of the
 * known ones goes out as UNSPECIFIED: a stop is never refused. Nothing waits, sends or allocates here. A stack that is already stopped stays as it is (a release in progress is cancelled). */
static inline void EstopEmit_RequestTrip(EstopEmit_t *e, uint32_t now_ms, uint8_t reason)
{
    EstopBrain_Trip(&e->brain, now_ms, Estop_ReasonKnown(reason) ? reason : (uint8_t)ESTOP_REASON_UNSPECIFIED);
    e->counters.requested_trips++;
}

/* A frame heard on 0x001 from somebody else, and the ESTOP_STATE of the board of a slot: handed to the brain as it is. */
static inline void EstopEmit_OnFrame(EstopEmit_t *e, uint32_t now_ms, const uint8_t *data, uint8_t dlc)
{
    EstopBrain_OnFrame(&e->brain, now_ms, data, dlc);
}

static inline void EstopEmit_OnSlotState(EstopEmit_t *e, uint8_t slot, const uint8_t *data, uint8_t dlc)
{
    EstopBrain_OnSlotState(&e->brain, slot, data, dlc);
}

static inline void EstopEmit_Poll_(EstopEmit_t *e, uint32_t now_ms)
{
    EstopQuery q;
    EstopReply r;
    q.tripped = e->brain.tripped;
    q.number = ++e->query_number;
    q.reason = e->brain.reason;
    e->next_poll_ms = (uint32_t)(now_ms + e->poll_ms);
    e->counters.polls++;
    if (!e->ops.query(e->ctx, &q, &r)) {
        e->counters.poll_failures++;
        return;
    }
    if (e->have_seq && !Estop_SeqNewer(r.seq, 1u, e->last_seq)) { /* a frozen or replayed answer does not keep the stack running */
        e->counters.stale_counter++;
        /* A CM4 that restarted counts from the start again. While the stack is stopped anyway, after a run of such answers the counter is taken as the new baseline (nothing is released
         * by it: a release still needs a new release id, the line and every board); while the stack runs, such an answer only lets the freshness run out. */
        if (++e->stale_run >= ESTOPLINK_RESYNC_AFTER && e->brain.tripped) {
            e->have_seq = 0u;
            e->stale_run = 0u;
            e->counters.resyncs++;
        }
        return;
    }
    e->stale_run = 0u;
    e->have_seq = 1u;
    e->last_seq = r.seq;
    e->have_good = 1u;
    e->last_good_ms = now_ms;
    e->last = r;
}

/* One step: call it every millisecond or so with the time. Decides, then sends every frame that is due on 0x001 (at most ESTOPLINK_FRAMES_PER_STEP). */
static inline void EstopEmit_Step(EstopEmit_t *e, uint32_t now_ms)
{
    if (ESTOP_DUE(now_ms, e->next_poll_ms)) EstopEmit_Poll_(e, now_ms);
    const uint8_t fresh = (uint8_t)(e->have_good && (uint32_t)(now_ms - e->last_good_ms) <= e->stale_ms);
    const uint8_t line = e->ops.line(e->ctx) ? 1u : 0u;
    e->permit = (uint8_t)(fresh && e->last.permit && line);
    if (!e->permit) {
        uint8_t reason = ESTOPLINK_REASON_MAILBOX_LOST;
        if (fresh && !e->last.permit) {
            reason = e->last.reason; /* the CM4 itself says stopped, with its own reason */
        } else if (fresh) {
            reason = ESTOPLINK_REASON_LINE_DISAGREES;
            e->counters.mismatched_line++;
        }
        if (!e->brain.tripped) e->counters.forced_trips++;
        EstopBrain_Trip(&e->brain, now_ms, reason);
    } else if (e->brain.tripped && e->brain.release_state != ESTOP_RELEASE_PENDING && e->last.release_asked && (!e->have_release_id || e->last.release_id != e->last_release_id)) {
        if (EstopBrain_RequestRelease(&e->brain, now_ms, e->last.mask)) {
            e->have_release_id = 1u;
            e->last_release_id = e->last.release_id;
            e->counters.releases_started++;
        }
    }
    uint8_t frame[8];
    for (unsigned i = 0; i < ESTOPLINK_FRAMES_PER_STEP; i++) {
        if (!EstopBrain_Tick(&e->brain, now_ms, frame)) break;
        if (e->ops.send(e->ctx, frame)) e->counters.frames_sent++;
        else e->counters.send_failures++;
    }
}

#endif /* HYDRA_UMC_ESTOP_LINK_H */
