/* =============================================================================
 * HYDRA-UMC Firmware - src/mcu_stm32h757/Common/ipc_server.h
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * ipc_server.h - the backend of the mailbox of the H757 board (HAL-free, host-testable). On that board the CM7 owns SPI3, FDCAN1 and I2C4, so it is the gateway
 * (Common/gateway_dispatch.h) and the CM4 is the core that answers what the gateway posts. This is the CM4 half: IpcServer_Step takes the command that the gateway posted (Ipc_TakeCommand),
 * hands it to the handler of the application and posts the answer (Ipc_PostResponse). It fails closed in every way a request can fail:
 *   - a command the handler does not know or refuses is answered with STATUS_ERROR (frame type 0x05, payload 0xFF), the answer the gateway gives the host for a tier that did not answer, so the
 *     gateway never waits for a time-out that the CM4 could have saved it;
 *   - a command whose seal does not match is dropped by the mailbox and answered with STATUS_ERROR too, and it is reported to the application through `on_fault` (the application stops
 *     what it keeps running: see Common/estop_link.h);
 *   - an answer that cannot be posted (the channel was not free in time, or the semaphore could not be taken) is reported through `on_fault` as well.
 * Nothing here touches the hardware: the mailbox is reached only through the IpcOps the caller gives, so tests/test_ipc_server.c runs it with the same double of the four semaphores as
 * tests/test_ipc_link.c. Nothing here has run on a board.
 * ============================================================================= */
#ifndef HYDRA_UMC_IPC_SERVER_H
#define HYDRA_UMC_IPC_SERVER_H

#include <stdint.h>
#include <string.h>

#include "ipc_link.h"

/* the answer of a command that was refused: the same two numbers as GW_FRAME_STATUS and GW_STATUS_ERROR of gateway_dispatch.h (tests/test_ipc_server.py checks it) */
#define IPCSRV_FRAME_STATUS 0x05u
#define IPCSRV_STATUS_ERROR 0xFFu

typedef struct {
    uint8_t type;
    uint8_t dlc;
    uint8_t payload[8];
} IpcServerReply;

/* The handler of the application: gets the frame type and the payload of the command and fills the reply. Returns 1 when there is a reply, 0 when the command is not known or is refused. */
typedef int (*IpcServerHandler)(void *ctx, uint8_t type, const uint8_t *payload, uint8_t dlc, IpcServerReply *reply);

/* Called when the mailbox failed: `why` is IPC_DAMAGED (a command that arrived damaged) or IPC_BUSY (an answer that could not be posted). May be NULL. */
typedef void (*IpcServerFault)(void *ctx, IpcStatus why);

typedef struct {
    uint32_t commands, answered, refused, damaged, post_failed;
} IpcServerCounters;

typedef struct {
    const IpcOps *ops;
    void *ops_ctx;
    IpcMailbox_t *mailbox;
    IpcServerHandler handler;
    IpcServerFault on_fault;
    void *ctx; /* handed to the handler and to `on_fault` */
    uint8_t resp_sequence;
    IpcServerCounters counters;
} IpcServer_t;

/* Returns 0 (and touches nothing) when the operations, the mailbox or the handler are missing. */
static inline int IpcServer_Init(IpcServer_t *s, const IpcOps *ops, void *ops_ctx, IpcMailbox_t *mailbox, IpcServerHandler handler, IpcServerFault on_fault, void *ctx)
{
    if (!s || !ops || !mailbox || !handler) return 0;
    memset(s, 0, sizeof *s);
    s->ops = ops;
    s->ops_ctx = ops_ctx;
    s->mailbox = mailbox;
    s->handler = handler;
    s->on_fault = on_fault;
    s->ctx = ctx;
    return 1;
}

static inline void IpcServer_Answer_(IpcServer_t *s, const IpcServerReply *reply)
{
    const IpcStatus status = Ipc_PostResponse(s->ops, s->ops_ctx, s->mailbox, &s->resp_sequence, reply->type, reply->payload, reply->dlc);
    if (status == IPC_OK) {
        s->counters.answered++;
        return;
    }
    s->counters.post_failed++;
    if (s->on_fault) s->on_fault(s->ctx, status);
}

static inline void IpcServer_AnswerError_(IpcServer_t *s)
{
    IpcServerReply reply;
    memset(&reply, 0, sizeof reply);
    reply.type = IPCSRV_FRAME_STATUS;
    reply.dlc = 1u;
    reply.payload[0] = IPCSRV_STATUS_ERROR;
    IpcServer_Answer_(s, &reply);
}

/* One step: call it from a task every millisecond or so. Returns 1 when a command was taken (answered or not), 0 when nothing was posted. */
static inline int IpcServer_Step(IpcServer_t *s)
{
    IpcMessage command;
    const IpcStatus taken = Ipc_TakeCommand(s->ops, s->ops_ctx, s->mailbox, &command);
    if (taken == IPC_NONE) return 0;
    if (taken != IPC_OK) { /* damaged: the mailbox acknowledged it and dropped it */
        s->counters.damaged++;
        if (s->on_fault) s->on_fault(s->ctx, IPC_DAMAGED);
        IpcServer_AnswerError_(s);
        return 1;
    }
    s->counters.commands++;
    IpcServerReply reply;
    memset(&reply, 0, sizeof reply);
    const uint8_t dlc = command.dlc > 8u ? 8u : command.dlc;
    if (s->handler(s->ctx, command.frame_type, command.payload, dlc, &reply) && reply.dlc <= 8u) {
        IpcServer_Answer_(s, &reply);
    } else {
        s->counters.refused++;
        IpcServer_AnswerError_(s);
    }
    return 1;
}

#endif /* HYDRA_UMC_IPC_SERVER_H */
