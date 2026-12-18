/* =============================================================================
 * HYDRA-UMC - src/mcu_stm32h757/CM7/GatewayCm7.h
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * The gateway task of the CM7 of the H757 board: the one place that joins the pieces that already exist, each in its own unit. The CM7 owns SPI3 (the host link towards the Jetson),
 * FDCAN1 (the stack bus) and I2C4, so it is the core that the CM4 is on the H745 board: it reads each request of the host (HostLinkSpi3, Common/host_link_master.h) and sends it
 * where its tier says (Common/gateway_dispatch.h): its own handlers (Common/gateway_self.h), the CM4 through the mailbox of the hardware semaphores (Common/ipc_link.h), or the
 * controller boards on FDCAN1 (GatewayFdcan1, Common/gateway_stack_a.h).
 *   GatewayCm7_Init  binds the stack tier to the FDCAN1 that the list of start-up stages (Cm7Bringup.h) left started, builds the gateway over the mailbox it is given, and only then starts
 *                    SPI3, so a request of the host can never arrive before the tiers behind it are ready. With no stack bus (NULL: the stage failed or is not built) the gateway still
 *                    runs and the host gets STATUS_ERROR for the stack tier, never silence.
 *   GatewayCm7_Step  one step of the transport; call it from a task every millisecond or so. A request that goes to the CM4 or to the stack waits for its answer inside the step (at
 *                    most the waits of Common/ipc_link.h and of config/gateway.cfg) and refreshes the watchdog while it waits.
 * With HYDRA_GATEWAY_FDCAN2 1 and a bus in the configuration, tier 3 goes to the tool head on FDCAN2 (GatewayFdcan2, Common/gateway_field.h), which refuses the stop identifiers; with
 * the switch off, or no bus, tier 3 is as it always was.
 * The emergency stop and the heartbeat of the safety zones do not travel here: the host link never carries the stop, and the CM4 keeps its own stop state and its own zones watch.
 * The hardware is reached only through the units this one calls, and the mailbox only through the IpcOps the caller gives; tests/test_gateway_cm7.c runs it against doubles of SPI3,
 * FDCAN1 and the mailbox. OFF by default: with HYDRA_GATEWAY_CM7 0 (as it ships) GatewayCm7.c compiles to an empty unit and nothing in main of the CM7 calls it. Not run on a board.
 * ========================================================================== */
#ifndef HYDRA_UMC_GATEWAY_CM7_H
#define HYDRA_UMC_GATEWAY_CM7_H

#ifndef HYDRA_GATEWAY_CM7
#define HYDRA_GATEWAY_CM7 0
#endif

#if HYDRA_GATEWAY_CM7

#include <stdint.h>

#include "stm32h7xx_hal.h"
#include "gateway_dispatch.h"
#include "host_link_master.h"
#include "ipc_link.h"

/* the starting values of config/host_link.cfg and config/gateway.cfg (tests/test_gateway_cm7.py keeps them equal to the files) */
#define GWCM7_STACK_TIMEOUT_MS 200u
#define GWCM7_FIELD_TIMEOUT_MS 200u
#define GWCM7_HOST_IDLE_INTERVAL_MS 50u
#define GWCM7_HOST_MIN_GAP_MS 2u
#define GWCM7_HOST_MAX_RETRIES 3u
#define GWCM7_HOST_DOWN_AFTER_FAILURES 5u
#define GWCM7_HOST_REQUIRE_SEAL 1u
#define GWCM7_HOST_READY_KNOWN 0u

typedef enum {
    GWCM7_OK = 0,
    GWCM7_E_ARGS = 1,      /* the configuration, the operations of the mailbox or the mailbox are missing: nothing was touched */
    GWCM7_E_STACK = 2,     /* the stack tier was refused (the time-out is outside 1..1000 ms): the host link was not started */
    GWCM7_E_HOST_LINK = 3, /* SPI3 or the transport refused its configuration: the gateway does not run */
    GWCM7_E_FIELD = 4      /* the field tier was refused (the time-out is outside 1..1000 ms): the host link was not started */
} GatewayCm7Status;

typedef struct {
    FDCAN_HandleTypeDef *stack_bus; /* FDCAN1 as the start-up stage left it, started; NULL when that stage did not work or is not built */
    uint32_t stack_timeout_ms;
    FDCAN_HandleTypeDef *field_bus; /* FDCAN2 as the field-bus stage left it, started; NULL (the default) leaves the field tier unrouted. Used only in a build with HYDRA_GATEWAY_FDCAN2 1 */
    uint32_t field_timeout_ms;
    HostLinkConfig host;
    const IpcOps *ipc;              /* the operations of this core on the mailbox (Common/ipc_hal.h on the board) */
    void *ipc_ctx;
    IpcMailbox_t *mailbox;
    int (*error_counters)(void *ctx, uint8_t *tec, uint8_t *rec); /* Fdcan1Start_ErrorCounters on the board; NULL: the query is not answered */
    void *error_ctx;
    void (*kick)(void);             /* the watchdog refresh while a frame waits for the stack (may be NULL) */
    volatile uint8_t *mailbox_busy; /* shared with the task that sends the stop frames: 1 while the gateway uses the mailbox; NULL (the default) when there is no such task */
} GatewayCm7Config;

/* Fills the configuration with the starting values above and the given pieces of hardware; the caller may change any field before GatewayCm7_Init. */
void GatewayCm7_Defaults(GatewayCm7Config *cfg, FDCAN_HandleTypeDef *stack_bus, const IpcOps *ipc, void *ipc_ctx, IpcMailbox_t *mailbox);

GatewayCm7Status GatewayCm7_Init(const GatewayCm7Config *cfg);

/* One step of the transport. Returns HOST_LINK_POLL_NOTHING when the gateway is not running. */
HostLinkPoll GatewayCm7_Step(uint32_t now_ms);

/* 1 once GatewayCm7_Init returned GWCM7_OK. */
int GatewayCm7_Running(void);

/* 1 when the stack tier is bound to a bus (0: the host gets STATUS_ERROR for it). */
int GatewayCm7_StackBound(void);

/* 1 when the field tier (FDCAN2, the tool head) is bound to a bus; 0 when it is not (a build without HYDRA_GATEWAY_FDCAN2, or no bus was given). */
int GatewayCm7_FieldBound(void);

const Gateway_t *GatewayCm7_Gateway(void);

#endif /* HYDRA_GATEWAY_CM7 */

#endif /* HYDRA_UMC_GATEWAY_CM7_H */
