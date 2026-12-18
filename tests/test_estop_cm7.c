/* =============================================================================
 * HYDRA-UMC Firmware - host test of the stop emitter of the CM7 (CM7/EstopCm7.c)
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * The unit runs against a double of the HAL (FDCAN with its two receive FIFOs, the pin of the line) and against the real CM4 side of the mailbox (ipc_server.h with the stop source of
 * estop_link.h) over a double of the semaphores. It checks: the refusals of the start, the pull-down of the line, stopped at power-up, a release that a person asked for and every board
 * confirmed, the frames of FIFO1 (0x001 from somebody else and the ESTOP_STATE of each slot), the request of the display, a mailbox that the gateway is using, a full transmit FIFO, the
 * plan of the receive filters and the refusal by the gateway of the question about the stop. Nothing here touches a semaphore, a pin or a bus. Evidence: simulator.
 */
#include <stdio.h>
#include <string.h>

#include "EstopCm7.h"
#include "fdcan_plan.h"
#include "gateway_dispatch.h"

static int failures = 0;
#define CHECK(cond, msg) do { if (!(cond)) { printf("  FAIL: %s (line %d)\n", (msg), __LINE__); failures++; } } while (0)

/* ---- the semaphores and the CM4 ---- */
enum { GATEWAY = 0, BACKEND = 1 };
static int owner[IPC_HSEM_CHANNELS];
static uint32_t now_ms;
static int gateway_core = GATEWAY, backend_core = BACKEND;
static IpcMailbox_t mailbox;
static EstopSource_t source;
static IpcServer_t server;
static int server_dead;

static uint32_t op_tick(void *ctx) { if (*(int *)ctx == GATEWAY) return now_ms++; return now_ms; }
static void op_refresh(void *ctx);
static int op_taken(void *ctx, uint32_t channel) { (void)ctx; return owner[channel] != -1; }
static int op_take(void *ctx, uint32_t channel)
{
    if (owner[channel] != -1) return 0;
    owner[channel] = *(int *)ctx;
    return 1;
}
static void op_release(void *ctx, uint32_t channel) { if (owner[channel] == *(int *)ctx) owner[channel] = -1; }
static void op_barrier(void *ctx) { (void)ctx; }
static const IpcOps OPS = {op_tick, op_refresh, op_taken, op_take, op_release, op_barrier};

static void op_refresh(void *ctx)
{
    (void)ctx;
    Ipc_Pump(&OPS, &gateway_core, IPC_ROLE_GATEWAY);
    if (!server_dead) (void)IpcServer_Step(&server);
}

/* ---- the HAL ---- */
GPIO_TypeDef stub_gpiok;
static FDCAN_HandleTypeDef bus;
static int line_mode; /* 0 follows the stop source, 1 stuck low */
static uint32_t line_pull, line_mode_set, clock_enabled;
static uint32_t tx_free;
typedef struct { uint32_t id; uint8_t data[8]; } Frame;
static Frame sent[4096];
static unsigned nsent;
static struct { uint32_t id, dlc, type, id_type; uint8_t data[8]; } fifo1[64];
static unsigned fifo_in, fifo_out;

void stub_line_clock_enable(void) { clock_enabled++; }
void HAL_GPIO_Init(GPIO_TypeDef *port, GPIO_InitTypeDef *init) { (void)port; line_pull = init->Pull; line_mode_set = init->Mode; }
GPIO_PinState HAL_GPIO_ReadPin(GPIO_TypeDef *port, uint16_t pin)
{
    (void)port;
    (void)pin;
    return (line_mode == 0 && EstopSource_Permit(&source)) ? GPIO_PIN_SET : GPIO_PIN_RESET;
}
uint32_t HAL_FDCAN_GetTxFifoFreeLevel(FDCAN_HandleTypeDef *h) { (void)h; return tx_free; }
HAL_StatusTypeDef HAL_FDCAN_AddMessageToTxFifoQ(FDCAN_HandleTypeDef *h, FDCAN_TxHeaderTypeDef *header, uint8_t *data)
{
    (void)h;
    CHECK(header->DataLength == 8u && header->IdType == FDCAN_STANDARD_ID && header->TxFrameType == FDCAN_DATA_FRAME, "a standard data frame of 8 bytes");
    if (nsent < sizeof sent / sizeof sent[0]) {
        sent[nsent].id = header->Identifier;
        memcpy(sent[nsent].data, data, 8);
        nsent++;
    }
    return HAL_OK;
}
uint32_t HAL_FDCAN_GetRxFifoFillLevel(FDCAN_HandleTypeDef *h, uint32_t fifo)
{
    (void)h;
    CHECK(fifo == FDCAN_RX_FIFO1, "the emitter reads FIFO1 only: FIFO0 is the gateway's");
    return fifo_in - fifo_out;
}
HAL_StatusTypeDef HAL_FDCAN_GetRxMessage(FDCAN_HandleTypeDef *h, uint32_t location, FDCAN_RxHeaderTypeDef *header, uint8_t *data)
{
    (void)h;
    (void)location;
    if (fifo_in == fifo_out) return HAL_ERROR;
    header->Identifier = fifo1[fifo_out % 64u].id;
    header->IdType = fifo1[fifo_out % 64u].id_type;
    header->RxFrameType = fifo1[fifo_out % 64u].type;
    header->DataLength = fifo1[fifo_out % 64u].dlc;
    memcpy(data, fifo1[fifo_out % 64u].data, 8);
    fifo_out++;
    return HAL_OK;
}

static void push(uint32_t id, const uint8_t *data, uint32_t dlc)
{
    memset(&fifo1[fifo_in % 64u], 0, sizeof fifo1[0]);
    fifo1[fifo_in % 64u].id = id;
    fifo1[fifo_in % 64u].dlc = dlc;
    fifo1[fifo_in % 64u].id_type = FDCAN_STANDARD_ID;
    fifo1[fifo_in % 64u].type = FDCAN_DATA_FRAME;
    memcpy(fifo1[fifo_in % 64u].data, data, dlc > 8u ? 8u : dlc);
    fifo_in++;
}

static volatile uint8_t busy;
static unsigned pumps;
static uint32_t t;

static void pump(uint32_t at) { (void)at; pumps++; }

static int backend_handler(void *ctx, uint8_t type, const uint8_t *payload, uint8_t dlc, IpcServerReply *reply)
{
    return EstopSource_Handle(ctx, type, payload, dlc, reply);
}

static void run(uint32_t ms, int confirm)
{
    for (uint32_t i = 0; i < ms; i++) {
        t++;
        now_ms = t;
        const EstopEmit_t *e = EstopCm7_Emitter();
        if (confirm && e != NULL && e->brain.release_state == ESTOP_RELEASE_PENDING) {
            const uint8_t state[4] = {ESTOP_STATE_READY, e->brain.epoch, 0, 0};
            push(FDCP_ESTOP_STATE_ID, state, 4u); /* the board of slot 0 */
        }
        EstopCm7_Step(t);
    }
}

static EstopCm7Config config(void)
{
    EstopCm7Config c;
    memset(&c, 0, sizeof c);
    c.bus = &bus;
    c.ipc = &OPS;
    c.ipc_ctx = &gateway_core;
    c.mailbox = &mailbox;
    c.mailbox_busy = &busy;
    c.pump = pump;
    return c;
}

static void setup(void)
{
    memset(&mailbox, 0, sizeof mailbox);
    for (unsigned i = 0; i < IPC_HSEM_CHANNELS; i++) owner[i] = -1;
    server_dead = line_mode = 0;
    tx_free = 4u;
    nsent = 0;
    fifo_in = fifo_out = 0;
    busy = 0;
    t = 1000;
    now_ms = t;
    EstopSource_Reset(&source);
    CHECK(IpcServer_Init(&server, &OPS, &backend_core, &mailbox, backend_handler, EstopSource_OnMailboxFault, &source), "the server of the CM4 starts");
}

static void release(void)
{
    run(30, 0); /* the CM4 has to know of a stop before a person can ask to end it */
    CHECK(EstopSource_RequestRelease(&source, 0x01u), "a person asks for the release of slot 0");
    run(100, 1);
}

static int running(void)
{
    const EstopEmit_t *e = EstopCm7_Emitter();
    return e != NULL && e->permit && !e->brain.tripped;
}

static void test_refusals(void)
{
    EstopCm7Config c;
    setup();
    CHECK(EstopCm7_Init(NULL, t) == ESTOPCM7_E_ARGS, "no configuration");
    c = config();
    c.ipc = NULL;
    CHECK(EstopCm7_Init(&c, t) == ESTOPCM7_E_ARGS, "no operations of the mailbox");
    c = config();
    c.mailbox = NULL;
    CHECK(EstopCm7_Init(&c, t) == ESTOPCM7_E_ARGS, "no mailbox");
    c = config();
    c.bus = NULL;
    CHECK(EstopCm7_Init(&c, t) == ESTOPCM7_E_BUS, "no stack bus");
    CHECK(EstopCm7_Emitter() == NULL, "an emitter that did not start is not there");
    CHECK(EstopCm7_RequestTrip(NULL, ESTOP_REASON_HARDWARE, t) == 0, "and takes no request, so the caller keeps it");
    EstopCm7_Step(t);
    CHECK(nsent == 0u, "and sends nothing");
}

static void test_start_release_and_frames(void)
{
    EstopCm7Config c = config();
    setup();
    pumps = 0;
    CHECK(EstopCm7_Init(&c, t) == ESTOPCM7_OK, "starts");
    CHECK(clock_enabled > 0u && line_mode_set == GPIO_MODE_INPUT && line_pull == GPIO_PULLDOWN, "the line is an input with a pull-down");
    run(30, 0);
    CHECK(pumps == 30u, "the requests of this core are taken on every step");
    CHECK(!running() && nsent > 0u, "power-up is stopped and says so");
    for (unsigned i = 0; i < nsent; i++) CHECK(sent[i].id == FDCP_ESTOP_ID, "only 0x001 is ever sent");
    release();
    CHECK(running(), "a release that a person asked for and the board confirmed lets the stack run");
    CHECK(EstopCm7_Counters()->rx_states > 0u, "the ESTOP_STATE of the board was read from FIFO1");

    /* a stop heard from somebody else */
    uint8_t stop[8] = {ESTOP_KIND_TRIP, ESTOP_REASON_HARDWARE, 0x01, 0, 0, 0, (uint8_t)(ESTOP_KIND_TRIP ^ 0xFFu), (uint8_t)(ESTOP_REASON_HARDWARE ^ 0xFFu)};
    push(FDCP_ESTOP_ID, stop, 8u);
    run(2, 0);
    CHECK(!running() && EstopCm7_Counters()->rx_frames > 0u, "a TRIP of a board stops the stack");

    release();
    CHECK(running(), "released again");
    push(FDCP_ESTOP_ID, stop, 3u); /* a frame of the wrong length */
    run(2, 0);
    CHECK(!running(), "a damaged frame stops too");

    release();
    CHECK(running(), "released again");
    push(0x600u, stop, 8u);
    push(FDCP_ESTOP_ID, stop, 8u);
    fifo1[(fifo_in - 1u) % 64u].type = FDCAN_REMOTE_FRAME;
    push(FDCP_ESTOP_ID, stop, 8u);
    fifo1[(fifo_in - 1u) % 64u].id_type = FDCAN_EXTENDED_ID;
    const uint32_t ignored = EstopCm7_Counters()->rx_ignored;
    run(2, 0);
    CHECK(running() && EstopCm7_Counters()->rx_ignored == ignored + 3u, "another id, a remote frame and an extended id are not frames of the stop");

    CHECK(EstopCm7_RequestTrip(NULL, ESTOP_REASON_HARDWARE, t) == 1, "the request of the display is taken");
    CHECK(!EstopCm7_Emitter()->permit || EstopCm7_Emitter()->brain.tripped, "and latches at once");
    run(20, 0);
    CHECK(!running() && source.tripped, "the CM4 takes the stop of the CM7");
}

static void test_mailbox_and_bus_faults(void)
{
    EstopCm7Config c = config();
    setup();
    CHECK(EstopCm7_Init(&c, t) == ESTOPCM7_OK, "starts");
    run(30, 0);
    release();
    CHECK(running(), "runs");
    busy = 1u;
    run(ESTOPLINK_STALE_MS_DEFAULT / 2u, 0);
    CHECK(running(), "a short use of the mailbox by the gateway does not stop: the last answer is still fresh");
    run(ESTOPLINK_STALE_MS_DEFAULT * 2u, 0);
    CHECK(!running(), "a mailbox that stays busy stops the stack");
    busy = 0u;
    release();
    CHECK(running(), "released again");
    server_dead = 1;
    run(ESTOPLINK_STALE_MS_DEFAULT * 2u, 0);
    CHECK(!running(), "a CM4 that does not answer stops the stack");
    server_dead = 0;
    release();
    line_mode = 1;
    run(3, 0);
    CHECK(!running(), "a line that is low stops the stack");
    line_mode = 0;
    release();
    CHECK(running(), "released again");
    tx_free = 0u;
    const unsigned before = nsent;
    run(30, 0);
    CHECK(nsent == before && EstopCm7_Emitter()->counters.send_failures > 0u, "a full transmit FIFO sends nothing and is counted: the boards latch on the silence");
}

static void test_receive_plan(void)
{
    FdcpConfig config_plan;
    FdcpPlan plan;
    FdcanPlan_Defaults(&config_plan);
    memset(&plan, 0xFF, sizeof plan);
    CHECK(FdcanPlan_Make(&config_plan, &plan) == FDCP_OK, "a plan");
    CHECK(plan.filter_fifo1 == 0u && plan.rx1_elements == 0u, "as it ships nothing goes to FIFO1");
    const uint32_t words = FdcanPlan_RamWords(&plan);
    const uint32_t filters = plan.filter_count;
    FdcanPlan_AddStopReceive(&plan);
    CHECK(plan.filter_count == 3u && plan.filter_fifo1 == 0x3u && plan.rx1_elements == FDCP_STOP_RX1_ELEMENTS, "two filters to FIFO1 before the window of the boards");
    CHECK(plan.filter[2].id == FDCP_STACKA_FILTER_ID && plan.filter[2].mask == FDCP_STACKA_FILTER_MASK, "the window stays on FIFO0");
    CHECK(FdcanPlan_RamWords(&plan) == words - filters + 3u + FDCP_STOP_RX1_ELEMENTS * FDCP_ELEMENT_WORDS, "the message RAM counts FIFO1");
    for (uint32_t slot = 0; slot < 8u; slot++) {
        const uint32_t state = 0x600u + slot * FDCP_STACKA_SLOT_WINDOW + 0x1Du;
        CHECK((state & FDCP_ESTOP_STATE_MASK) == FDCP_ESTOP_STATE_ID, "the ESTOP_STATE of every slot matches");
    }
    for (uint32_t id = 0; id < 0x800u; id++)
        if ((id & FDCP_ESTOP_STATE_MASK) == FDCP_ESTOP_STATE_ID) CHECK(id >= 0x600u && (id & 0x3Fu) == 0x1Du, "and nothing else does");
}

static int stack_never(void *ctx, uint8_t slot, uint8_t type, const uint8_t *payload, uint8_t dlc, GatewayReply *reply)
{
    (void)ctx; (void)slot; (void)type; (void)payload; (void)dlc; (void)reply;
    return 0;
}
static int self_never(void *ctx, uint8_t type, const uint8_t *payload, uint8_t dlc, GatewayReply *reply)
{
    (void)ctx; (void)type; (void)payload; (void)dlc; (void)reply;
    return 0;
}

static void test_gateway_shares_the_mailbox(void)
{
    static const GatewayOps ops = {self_never, stack_never, NULL};
    Gateway_t gateway;
    uint8_t request[12] = {0}, answer[12];
    setup();
    CHECK(Gateway_Init(&gateway, &ops, NULL, &OPS, &gateway_core, &mailbox), "the gateway starts");
    CHECK(gateway.mailbox_busy == NULL, "alone on the mailbox as it starts");
    gateway.mailbox_busy = &busy;
    request[0] = GW_TARGET_OTHER;
    request[2] = GW_STOP_QUERY_TYPE;
    request[3] = 8u;
    CHECK(Gateway_Dispatch(&gateway, request, answer) == 1 && answer[2] == GW_FRAME_STATUS, "the question about the stop is refused to the host");
    CHECK(gateway.counters.other_errors == 1u && server.counters.commands == 0u && busy == 0u, "and never reaches the CM4");
    request[2] = GW_STOP_REPLY_TYPE;
    CHECK(Gateway_Dispatch(&gateway, request, answer) == 1 && answer[2] == GW_FRAME_STATUS, "so is the reply type");
    request[2] = ESTOPLINK_CMD_TRIP;
    request[3] = 1u;
    request[4] = ESTOP_REASON_HARDWARE;
    CHECK(Gateway_Dispatch(&gateway, request, answer) == 1 && answer[2] == ESTOPLINK_CMD_REPLY, "a TRIP of the host reaches the CM4 and is answered");
    CHECK(busy == 0u && source.tripped, "the mailbox is free again");
    server_dead = 1;
    CHECK(Gateway_Dispatch(&gateway, request, answer) == 1 && answer[2] == GW_FRAME_STATUS && busy == 0u, "a CM4 that does not answer frees the mailbox too");
}

int main(void)
{
    test_refusals();
    test_start_release_and_frames();
    test_mailbox_and_bus_faults();
    test_receive_plan();
    test_gateway_shares_the_mailbox();
    if (failures) {
        printf("%d check(s) failed\n", failures);
        return 1;
    }
    printf("estop_cm7 host logic tests passed\n");
    return 0;
}
