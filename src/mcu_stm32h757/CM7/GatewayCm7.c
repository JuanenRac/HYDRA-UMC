/* =============================================================================
 * HYDRA-UMC - src/mcu_stm32h757/CM7/GatewayCm7.c
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * The gateway task of the CM7; see GatewayCm7.h. It needs the host link driver and the FDCAN1 binding built in (HYDRA_HOST_LINK_MASTER, HYDRA_GATEWAY_FDCAN1).
 * ========================================================================== */
#include "GatewayCm7.h"

#if HYDRA_GATEWAY_CM7

#include "GatewayFdcan1.h"
#include "HostLinkSpi3.h"
#include "gateway_self.h"
#include "gateway_stack_a.h"

#if !HYDRA_HOST_LINK_MASTER || !HYDRA_GATEWAY_FDCAN1
#error "the gateway of the CM7 joins the host link and the stack tier: build it with HYDRA_HOST_LINK_MASTER=1 and HYDRA_GATEWAY_FDCAN1=1"
#endif

static Gateway_t g_gateway;
static GatewaySelf_t g_self;
static GatewayStackA_t *g_stack;
static int g_running;

#if HYDRA_GATEWAY_FDCAN2
#include "GatewayFdcan2.h"
#include "gateway_field.h"

static GatewayField_t *g_field;

static int GatewayCm7_OnField(void *ctx, uint8_t slot, uint8_t type, const uint8_t *payload, uint8_t dlc, GatewayReply *reply)
{
    (void)ctx;
    if (g_field == NULL) return 0; /* no bus behind the tier: the gateway answers STATUS_ERROR */
    return GatewayField_Exchange(g_field, slot, type, payload, dlc, reply);
}
#endif

static int GatewayCm7_NoCounters(void *ctx, uint8_t *tec, uint8_t *rec)
{
    (void)ctx;
    (void)tec;
    (void)rec;
    return 0; /* silence is the truthful answer when the counters cannot be read */
}

static int GatewayCm7_OnSelf(void *ctx, uint8_t type, const uint8_t *payload, uint8_t dlc, GatewayReply *reply)
{
    (void)ctx;
    return GatewaySelf_Handle(&g_self, type, payload, dlc, reply);
}

static int GatewayCm7_OnStack(void *ctx, uint8_t slot, uint8_t type, const uint8_t *payload, uint8_t dlc, GatewayReply *reply)
{
    (void)ctx;
    if (g_stack == NULL) return 0; /* no bus behind the tier: the gateway answers STATUS_ERROR */
    return GatewayStackA_Exchange(g_stack, slot, type, payload, dlc, reply);
}

static int GatewayCm7_Dispatch(void *ctx, const uint8_t *request, uint8_t *answer12)
{
    (void)ctx;
    return Gateway_Dispatch(&g_gateway, request, answer12);
}

void GatewayCm7_Defaults(GatewayCm7Config *cfg, FDCAN_HandleTypeDef *stack_bus, const IpcOps *ipc, void *ipc_ctx, IpcMailbox_t *mailbox)
{
    memset(cfg, 0, sizeof *cfg);
    cfg->stack_bus = stack_bus;
    cfg->stack_timeout_ms = GWCM7_STACK_TIMEOUT_MS;
    cfg->field_bus = NULL; /* the field tier is routed only when a bus is given */
    cfg->field_timeout_ms = GWCM7_FIELD_TIMEOUT_MS;
    cfg->host.idle_interval_ms = GWCM7_HOST_IDLE_INTERVAL_MS;
    cfg->host.min_gap_ms = GWCM7_HOST_MIN_GAP_MS;
    cfg->host.max_retries = GWCM7_HOST_MAX_RETRIES;
    cfg->host.down_after_failures = GWCM7_HOST_DOWN_AFTER_FAILURES;
    cfg->host.require_seal = GWCM7_HOST_REQUIRE_SEAL;
    cfg->host.ready_known = GWCM7_HOST_READY_KNOWN;
    cfg->ipc = ipc;
    cfg->ipc_ctx = ipc_ctx;
    cfg->mailbox = mailbox;
}

GatewayCm7Status GatewayCm7_Init(const GatewayCm7Config *cfg)
{
    g_running = 0;
    g_stack = NULL;
    if (cfg == NULL || cfg->ipc == NULL || cfg->mailbox == NULL) return GWCM7_E_ARGS;

    if (cfg->stack_bus != NULL) {
        g_stack = GatewayFdcan1_Bind(cfg->stack_bus, cfg->stack_timeout_ms, cfg->kick);
        if (g_stack == NULL) return GWCM7_E_STACK;
    }

#if HYDRA_GATEWAY_FDCAN2
    g_field = NULL;
    if (cfg->field_bus != NULL) {
        g_field = GatewayFdcan2_Bind(cfg->field_bus, cfg->field_timeout_ms, cfg->kick);
        if (g_field == NULL) return GWCM7_E_FIELD;
    }
    const GatewayOps ops = {GatewayCm7_OnSelf, GatewayCm7_OnStack, cfg->field_bus != NULL ? GatewayCm7_OnField : NULL};
#else
    const GatewayOps ops = {GatewayCm7_OnSelf, GatewayCm7_OnStack, NULL};
#endif
    if (!GatewaySelf_Init(&g_self, cfg->error_counters != NULL ? cfg->error_counters : GatewayCm7_NoCounters, cfg->error_ctx)) return GWCM7_E_ARGS;
    if (!Gateway_Init(&g_gateway, &ops, NULL, cfg->ipc, cfg->ipc_ctx, cfg->mailbox)) return GWCM7_E_ARGS;
    g_gateway.mailbox_busy = cfg->mailbox_busy;

    /* the link starts last: from here on a request of the host reaches the tiers above */
    if (!HostLinkSpi3_Init(&cfg->host, GatewayCm7_Dispatch, NULL)) return GWCM7_E_HOST_LINK;
    g_running = 1;
    return GWCM7_OK;
}

HostLinkPoll GatewayCm7_Step(uint32_t now_ms)
{
    if (!g_running) return HOST_LINK_POLL_NOTHING;
    return HostLinkSpi3_Poll(now_ms);
}

int GatewayCm7_Running(void)
{
    return g_running;
}

int GatewayCm7_StackBound(void)
{
    return g_stack != NULL;
}

int GatewayCm7_FieldBound(void)
{
#if HYDRA_GATEWAY_FDCAN2
    return g_field != NULL;
#else
    return 0;
#endif
}

const Gateway_t *GatewayCm7_Gateway(void)
{
    return &g_gateway;
}

#endif /* HYDRA_GATEWAY_CM7 */
