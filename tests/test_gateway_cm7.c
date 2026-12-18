/* =============================================================================
 * HYDRA-UMC Firmware - tests/test_gateway_cm7.c
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * Host test of the gateway task of the CM7 (src/mcu_stm32h757/CM7/GatewayCm7.c) with the real host link driver (HostLinkSpi3.c) and the real FDCAN1 binding (GatewayFdcan1.c) over
 * doubles of the three things it reaches: SPI3 (the double plays the Jetson: it hands in sealed frames and records what the board clocked out), FDCAN1 (a transmit record and a
 * receive queue) and the mailbox of the hardware semaphores (a backend that answers, stays silent or damages its answer). Cases: the refusal of a configuration that cannot work
 * (nothing is started), the start order (the stack tier is bound before SPI3 starts), a request of each tier and the answer that the next transaction carries, a stack with no
 * bus or no answer, a backend that stays silent (STATUS_ERROR, never silence), the frames of the host that are not run (damaged, unsealed, repeated, unknown tier), a failing
 * peripheral and an initialisation that is run again; and the field tier (FDCAN2): its refusals, its order of start, a request and its answer, the stop identifiers that never leave. Evidence: simulator.
 *
 *   cc -std=c11 -Wall -Wextra -DHYDRA_PLATFORM_H757 -DHYDRA_GATEWAY_CM7=1 -DHYDRA_HOST_LINK_MASTER=1 -DHYDRA_GATEWAY_FDCAN1=1 -DHYDRA_GATEWAY_FDCAN2=1 -Itests/stubs/h7gateway -Isrc/mcu_stm32h757/CM7 \
 *      -Isrc/mcu_stm32h757/CM4/boot -Isrc/mcu_stm32h757/Common -o test_gateway_cm7 tests/test_gateway_cm7.c src/mcu_stm32h757/CM7/GatewayCm7.c \
 *      src/mcu_stm32h757/CM7/HostLinkSpi3.c src/mcu_stm32h757/CM7/GatewayFdcan1.c src/mcu_stm32h757/CM7/GatewayFdcan2.c
 */
#include <stdio.h>
#include <string.h>

#include "GatewayCm7.h"
#include "HostLinkSpi3.h"
#include "gateway_self.h"

#if !HYDRA_GATEWAY_CM7 || !HYDRA_GATEWAY_FDCAN2
#error "this test is for the gateway task with its switches on: build it with -DHYDRA_GATEWAY_CM7=1 -DHYDRA_HOST_LINK_MASTER=1 -DHYDRA_GATEWAY_FDCAN1=1 -DHYDRA_GATEWAY_FDCAN2=1"
#endif

static int failures = 0;
#define CHECK(cond, msg) do { if (!(cond)) { printf("  FAIL: %s (line %d)\n", (msg), __LINE__); failures++; } } while (0)

/* ---- the pins, the clocks and SPI3 ------------------------------------------------------------------------------------------------------------------------------------ */
GPIO_TypeDef stub_gpioa;
GPIO_TypeDef stub_gpiob;
SPI_TypeDef stub_spi3;

static unsigned clock_seen[3];
static unsigned gpio_inits, spi_inits, spi_transfers, spi_aborts;
static unsigned stack_bound_before_spi, field_bound_before_spi;
static int spi_init_fails, spi_transfer_fails;
static SPI_InitTypeDef spi_init_seen;
static SPI_TypeDef *spi_instance_seen;
static uint8_t spi_tx[16][HOST_LINK_FRAME_BYTES];
static uint8_t spi_next_rx[HOST_LINK_FRAME_BYTES];
static unsigned fdcan_adds, field_adds;

void stub_clock_enable(int which)
{
    if (which >= 0 && which < 3) clock_seen[which]++;
}
void HAL_GPIO_Init(GPIO_TypeDef *port, GPIO_InitTypeDef *init) { (void)port; (void)init; gpio_inits++; }
void HAL_GPIO_WritePin(GPIO_TypeDef *port, uint16_t pin, GPIO_PinState state) { (void)port; (void)pin; (void)state; }
HAL_StatusTypeDef HAL_SPI_Init(SPI_HandleTypeDef *hspi)
{
    spi_inits++;
    spi_instance_seen = hspi->Instance;
    spi_init_seen = hspi->Init;
    stack_bound_before_spi = fdcan_adds == 0u && GatewayCm7_StackBound() ? 1u : 0u;
    field_bound_before_spi = field_adds == 0u && GatewayCm7_FieldBound() ? 1u : 0u;
    return spi_init_fails ? HAL_ERROR : HAL_OK;
}
HAL_StatusTypeDef HAL_SPI_TransmitReceive(SPI_HandleTypeDef *hspi, uint8_t *tx, uint8_t *rx, uint16_t size, uint32_t timeout)
{
    (void)hspi; (void)timeout;
    if (size != HOST_LINK_FRAME_BYTES) return HAL_ERROR;
    memcpy(spi_tx[spi_transfers % 16u], tx, size);
    spi_transfers++;
    if (spi_transfer_fails) return HAL_TIMEOUT;
    memcpy(rx, spi_next_rx, size);
    return HAL_OK;
}
HAL_StatusTypeDef HAL_SPI_Abort(SPI_HandleTypeDef *hspi) { (void)hspi; spi_aborts++; return HAL_OK; }

/* ---- FDCAN1 and the tick ----------------------------------------------------------------------------------------------------------------------------------------------- */
typedef struct { uint32_t id; uint8_t dlc; uint8_t data[8]; } CanRx;
static uint32_t tick;
static FDCAN_TxHeaderTypeDef can_tx_seen;
static uint8_t can_tx_data[8];
static CanRx can_rx[4];
static unsigned can_rx_count, can_rx_read;
static unsigned kicks;
/* FDCAN2, the field bus: its own handle, its own transmit record and receive queue */
static FDCAN_HandleTypeDef *field_handle;
static FDCAN_TxHeaderTypeDef field_tx_seen;
static uint8_t field_tx_data[8];
static CanRx field_rx[4];
static unsigned field_rx_count, field_rx_read;

uint32_t HAL_GetTick(void) { return tick++; }
uint32_t HAL_FDCAN_GetTxFifoFreeLevel(FDCAN_HandleTypeDef *h) { (void)h; return 3u; }
HAL_StatusTypeDef HAL_FDCAN_AddMessageToTxFifoQ(FDCAN_HandleTypeDef *h, FDCAN_TxHeaderTypeDef *header, uint8_t *data)
{
    if (h == field_handle) {
        field_adds++;
        field_tx_seen = *header;
        memcpy(field_tx_data, data, 8);
        return HAL_OK;
    }
    fdcan_adds++;
    can_tx_seen = *header;
    memcpy(can_tx_data, data, 8);
    return HAL_OK;
}
uint32_t HAL_FDCAN_GetRxFifoFillLevel(FDCAN_HandleTypeDef *h, uint32_t fifo)
{
    if (fifo != FDCAN_RX_FIFO0) return 0u;
    return h == field_handle ? (field_rx_count - field_rx_read) : (can_rx_count - can_rx_read);
}
HAL_StatusTypeDef HAL_FDCAN_GetRxMessage(FDCAN_HandleTypeDef *h, uint32_t fifo, FDCAN_RxHeaderTypeDef *header, uint8_t *data)
{
    (void)fifo;
    const CanRx *r = h == field_handle ? &field_rx[field_rx_read++] : &can_rx[can_rx_read++];
    memset(header, 0, sizeof *header);
    header->Identifier = r->id;
    header->IdType = FDCAN_STANDARD_ID;
    header->RxFrameType = FDCAN_DATA_FRAME;
    header->DataLength = r->dlc;
    memcpy(data, r->data, 8);
    return HAL_OK;
}
static void kick(void) { kicks++; }
static void can_reply(uint32_t id, uint8_t first)
{
    CanRx *r = &can_rx[can_rx_count++];
    r->id = id;
    r->dlc = 2u;
    for (unsigned i = 0; i < 8u; i++) r->data[i] = (uint8_t)(first + i);
}

static void field_reply(uint32_t id, uint8_t first)
{
    CanRx *r = &field_rx[field_rx_count++];
    r->id = id;
    r->dlc = 3u;
    for (unsigned i = 0; i < 8u; i++) r->data[i] = (uint8_t)(first + i);
}

/* ---- the mailbox: the gateway is this core, the backend answers from the refresh of the watchdog ------------------------------------------------------------------------- */
enum { GATEWAY = 0, BACKEND = 1 };
enum { BACKEND_ANSWERS = 0, BACKEND_SILENT = 1 };
typedef struct { int owner[IPC_HSEM_CHANNELS]; uint32_t now; int backend_mode; unsigned commands_seen; IpcMessage last_command; uint8_t backend_sequence; } World;
typedef struct { World *world; int core; } Core;
static IpcMailbox_t mailbox;
static World world;
static Core gateway_core = {&world, GATEWAY};
static Core backend_core = {&world, BACKEND};

static uint32_t op_tick(void *ctx) { return ((Core *)ctx)->world->now++; }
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
static void op_refresh(void *ctx);
static const IpcOps OPS = {op_tick, op_refresh, op_taken, op_take, op_release, op_barrier};
static void op_refresh(void *ctx)
{
    World *w = ((Core *)ctx)->world;
    IpcMessage command;
    if (Ipc_TakeCommand(&OPS, &backend_core, &mailbox, &command) != IPC_OK) return;
    w->commands_seen++;
    w->last_command = command;
    if (w->backend_mode == BACKEND_SILENT) return;
    const uint8_t answer[3] = {0xA1, command.frame_type, command.dlc};
    (void)Ipc_PostResponse(&OPS, &backend_core, &mailbox, &w->backend_sequence, 0x09, answer, 3);
}

/* ---- the error counters of the bus -------------------------------------------------------------------------------------------------------------------------------------- */
static int counters_ok = 1;
static int read_counters(void *ctx, uint8_t *tec, uint8_t *rec)
{
    (void)ctx;
    if (!counters_ok) return 0;
    *tec = 3u;
    *rec = 0x85u; /* the receive counter is 7 bits: the answer masks it */
    return 1;
}

/* ---- the Jetson ----------------------------------------------------------------------------------------------------------------------------------------------------------- */
static uint8_t host_seq;
static void host_silence(void) { memset(spi_next_rx, 0xFF, sizeof spi_next_rx); }
static void host_frame(uint8_t tier, uint8_t slot, uint8_t type, uint8_t dlc, const uint8_t *payload)
{
    memset(spi_next_rx, 0, sizeof spi_next_rx);
    spi_next_rx[0] = tier;
    spi_next_rx[1] = slot;
    spi_next_rx[2] = type;
    spi_next_rx[3] = dlc;
    if (payload) memcpy(spi_next_rx + 4, payload, dlc > 8u ? 8u : dlc);
    SpiWire_Seal(spi_next_rx, ++host_seq);
}
static void host_idle(void) { host_frame(0, 0, HOST_LINK_IDLE_TYPE, 0, NULL); }

static uint32_t now_ms;
/* one step of the gateway 60 ms after the last one (past the idle interval, so a transaction always runs), with the frame that the host was told to hand in */
static HostLinkPoll step(void)
{
    now_ms += 60u;
    return GatewayCm7_Step(now_ms);
}
static const uint8_t *last_tx(void) { return spi_tx[(spi_transfers - 1u) % 16u]; }

static void world_reset(void)
{
    memset(&world, 0, sizeof world);
    for (unsigned i = 0; i < IPC_HSEM_CHANNELS; i++) world.owner[i] = -1;
    memset((void *)&mailbox, 0, sizeof mailbox);
}
static void reset(void)
{
    memset(clock_seen, 0, sizeof clock_seen);
    gpio_inits = spi_inits = spi_transfers = spi_aborts = 0u;
    spi_init_fails = spi_transfer_fails = 0;
    fdcan_adds = field_adds = 0u;
    field_rx_count = field_rx_read = 0u;
    can_rx_count = can_rx_read = 0u;
    kicks = 0u;
    tick = 0u;
    now_ms = 0u;
    host_seq = 0u;
    counters_ok = 1;
    host_silence();
    world_reset();
}

static GatewayCm7Config make(FDCAN_HandleTypeDef *bus)
{
    GatewayCm7Config cfg;
    GatewayCm7_Defaults(&cfg, bus, &OPS, &gateway_core, &mailbox);
    cfg.error_counters = read_counters;
    cfg.kick = kick;
    return cfg;
}

int main(void)
{
    FDCAN_GlobalTypeDef instance = {1};
    FDCAN_HandleTypeDef bus = {&instance};
    const uint8_t seven = 0x77u;
    uint8_t seen_seq = 0u;

    /* nothing runs before the initialisation */
    CHECK(GatewayCm7_Running() == 0 && GatewayCm7_StackBound() == 0, "not running before Init");
    CHECK(GatewayCm7_Step(0u) == HOST_LINK_POLL_NOTHING, "a step before Init does nothing");

    /* the defaults are the values of the configuration files */
    reset();
    GatewayCm7Config cfg = make(&bus);
    CHECK(cfg.stack_bus == &bus && cfg.stack_timeout_ms == 200u && cfg.host.idle_interval_ms == 50u && cfg.host.min_gap_ms == 2u && cfg.host.max_retries == 3u, "the defaults of the two files");
    CHECK(cfg.host.down_after_failures == 5u && cfg.host.require_seal == 1u && cfg.host.ready_known == 0u && cfg.ipc == &OPS && cfg.mailbox == &mailbox, "the defaults of the link and the pieces");

    /* a configuration that cannot work starts nothing */
    CHECK(GatewayCm7_Init(NULL) == GWCM7_E_ARGS, "no configuration");
    GatewayCm7Config bad = cfg;
    bad.ipc = NULL;
    CHECK(GatewayCm7_Init(&bad) == GWCM7_E_ARGS, "no mailbox operations");
    bad = cfg;
    bad.mailbox = NULL;
    CHECK(GatewayCm7_Init(&bad) == GWCM7_E_ARGS, "no mailbox");
    bad = cfg;
    bad.stack_timeout_ms = 0u;
    CHECK(GatewayCm7_Init(&bad) == GWCM7_E_STACK, "a time-out of 0 refuses the stack tier");
    bad.stack_timeout_ms = 1001u;
    CHECK(GatewayCm7_Init(&bad) == GWCM7_E_STACK, "a time-out over 1000 refuses the stack tier");
    CHECK(spi_inits == 0u && gpio_inits == 0u && GatewayCm7_Running() == 0, "a refused start does not touch SPI3 or its pins");
    CHECK(step() == HOST_LINK_POLL_NOTHING && spi_transfers == 0u, "and the step does nothing");

    /* the host link refuses its configuration, or the peripheral fails to start */
    bad = cfg;
    bad.host.idle_interval_ms = 0u;
    CHECK(GatewayCm7_Init(&bad) == GWCM7_E_HOST_LINK && GatewayCm7_Running() == 0 && spi_inits == 0u, "a link configuration that cannot work");
    bad = cfg;
    bad.host.ready_known = 1u;
    CHECK(GatewayCm7_Init(&bad) == GWCM7_E_HOST_LINK && spi_inits == 0u, "READY declared wired while the build has no pin for it");
    spi_init_fails = 1;
    CHECK(GatewayCm7_Init(&cfg) == GWCM7_E_HOST_LINK && GatewayCm7_Running() == 0 && spi_inits == 1u, "SPI3 refused by the HAL");
    CHECK(step() == HOST_LINK_POLL_NOTHING && spi_transfers == 0u, "a gateway that did not start never clocks the line");

    /* a good start, and in the right order: the stack tier is bound before SPI3 starts */
    reset();
    cfg = make(&bus);
    CHECK(GatewayCm7_Init(&cfg) == GWCM7_OK && GatewayCm7_Running() == 1 && GatewayCm7_StackBound() == 1, "a good start");
    CHECK(stack_bound_before_spi == 1u, "the stack tier was bound before SPI3 started");
    CHECK(spi_inits == 1u && spi_instance_seen == SPI3 && spi_init_seen.Mode == SPI_MODE_MASTER && spi_init_seen.BaudRatePrescaler == SPI_BAUDRATEPRESCALER_16 && spi_init_seen.NSS == SPI_NSS_SOFT, "SPI3 as master at the prescaler of the profile");
    CHECK(gpio_inits == 3u && clock_seen[STUB_CLOCK_GPIOA] == 1u && clock_seen[STUB_CLOCK_GPIOB] == 1u && clock_seen[STUB_CLOCK_SPI3] == 1u, "the pins and the clocks");
    CHECK(GatewayCm7_Gateway() != NULL, "the gateway object is reachable for the counters");

    /* the first transaction is an idle frame; the host answers with a request for the stack in slot 1 */
    host_frame(GW_TARGET_STACKA, 1u, 0x01u, 1u, &seven);
    can_reply(0x640UL + 0x05UL, 0x30u);
    CHECK(step() == HOST_LINK_POLL_DONE, "the first transaction runs");
    CHECK(spi_transfers == 1u && last_tx()[2] == HOST_LINK_IDLE_TYPE && SpiWire_Check(last_tx(), &seen_seq) == SPI_WIRE_SEALED_OK, "it clocked a sealed idle frame out");
    CHECK(fdcan_adds == 1u && can_tx_seen.Identifier == 0x641UL && can_tx_data[0] == 0x77u && can_tx_seen.DataLength == 1u, "the request went to FDCAN1 on the id of slot 1");
    CHECK(GatewayCm7_Gateway()->counters.to_stack_a == 1u && GatewayCm7_Gateway()->counters.stack_a_errors == 0u && kicks > 0u, "counted as an answered stack request, watchdog kicked while waiting");
    host_idle();
    CHECK(step() == HOST_LINK_POLL_DONE, "the next transaction carries the answer");
    CHECK(last_tx()[0] == GW_TARGET_STACKA && last_tx()[1] == 1u && last_tx()[2] == 0x05u && last_tx()[3] == 2u && last_tx()[4] == 0x30u && last_tx()[5] == 0x31u, "the answer of the board went back to the host");

    /* a request for the same sequence again is not run twice */
    uint8_t again[HOST_LINK_FRAME_BYTES];
    host_frame(GW_TARGET_STACKA, 2u, 0x01u, 0u, NULL);
    memcpy(again, spi_next_rx, sizeof again);
    can_reply(0x680UL + 0x02UL, 0x10u);
    (void)step();
    const unsigned adds_after_first = fdcan_adds;
    memcpy(spi_next_rx, again, sizeof again);
    (void)step();
    CHECK(fdcan_adds == adds_after_first && HostLinkSpi3_Instance()->counters.duplicates == 1u, "a repeated sequence is not run twice");

    /* the gateway's own query of the error counters, with and without the counters */
    host_frame(GW_TARGET_SELF, 0u, GSELF_QUERY_ERROR_COUNTERS, 0u, NULL);
    (void)step();
    host_idle();
    (void)step();
    CHECK(last_tx()[0] == GW_TARGET_SELF && last_tx()[2] == GSELF_ERROR_COUNTERS_RESPONSE && last_tx()[3] == 2u && last_tx()[4] == 3u && last_tx()[5] == 0x05u, "the error counters of the bus, the receive one masked to 7 bits");
    counters_ok = 0;
    host_frame(GW_TARGET_SELF, 0u, GSELF_QUERY_ERROR_COUNTERS, 0u, NULL);
    (void)step();
    host_idle();
    (void)step();
    CHECK(last_tx()[2] == HOST_LINK_IDLE_TYPE, "counters that cannot be read give silence, not a zero");
    host_frame(GW_TARGET_SELF, 0u, 0x42u, 0u, NULL);
    (void)step();
    CHECK(GatewayCm7_Gateway()->counters.self_silent == 2u, "a type the gateway does not know is not answered");

    /* the other core, through the mailbox: it answers, then it stays silent (STATUS_ERROR, not silence) */
    host_frame(GW_TARGET_OTHER, 0u, 0x30u, 1u, &seven);
    (void)step();
    CHECK(world.commands_seen == 1u && world.last_command.frame_type == 0x30u && world.last_command.dlc == 1u && world.last_command.payload[0] == 0x77u, "the command reached the mailbox");
    host_idle();
    (void)step();
    CHECK(last_tx()[0] == GW_TARGET_OTHER && last_tx()[2] == 0x09u && last_tx()[3] == 3u && last_tx()[4] == 0xA1u && last_tx()[5] == 0x30u, "the answer of the backend went back to the host");
    world.backend_mode = BACKEND_SILENT;
    host_frame(GW_TARGET_OTHER, 0u, 0x30u, 0u, NULL);
    (void)step();
    host_idle();
    (void)step();
    CHECK(last_tx()[0] == GW_TARGET_OTHER && last_tx()[2] == GW_FRAME_STATUS && last_tx()[3] == 1u && last_tx()[4] == GW_STATUS_ERROR && GatewayCm7_Gateway()->counters.other_errors == 1u, "a silent backend gives STATUS_ERROR");

    /* a stack board that does not answer: STATUS_ERROR with the slot */
    host_frame(GW_TARGET_STACKA, 3u, 0x01u, 0u, NULL);
    (void)step();
    host_idle();
    (void)step();
    CHECK(last_tx()[0] == GW_TARGET_STACKA && last_tx()[1] == 3u && last_tx()[2] == GW_FRAME_STATUS && last_tx()[4] == GW_STATUS_ERROR, "a silent board gives STATUS_ERROR");

    /* a tier that does not exist is not answered; a damaged frame and an unsealed one are not run */
    host_frame(7u, 0u, 0x01u, 0u, NULL);
    (void)step();
    CHECK(GatewayCm7_Gateway()->counters.unknown_tier == 1u, "an unknown tier is counted");
    const unsigned dispatched = HostLinkSpi3_Instance()->counters.dispatched;
    host_frame(GW_TARGET_STACKA, 1u, 0x01u, 0u, NULL);
    spi_next_rx[SPI_WIRE_OFS_CRC + 1u] ^= 0xFFu;
    (void)step();
    CHECK(HostLinkSpi3_Instance()->counters.bad_crc == 1u && HostLinkSpi3_Instance()->counters.dispatched == dispatched, "a damaged frame is not run");
    host_frame(GW_TARGET_STACKA, 1u, 0x01u, 0u, NULL);
    spi_next_rx[SPI_WIRE_OFS_MARKER] = 0u;
    (void)step();
    CHECK(HostLinkSpi3_Instance()->counters.unsealed == 1u && HostLinkSpi3_Instance()->counters.dispatched == dispatched, "an unsealed frame is refused while the seal is required");

    /* a peripheral that fails: the step says so, the transfer is aborted and the gateway keeps running */
    spi_transfer_fails = 1;
    CHECK(step() == HOST_LINK_POLL_XFER_FAIL && spi_aborts == 1u && GatewayCm7_Running() == 1, "a failing transfer is reported and aborted");
    spi_transfer_fails = 0;

    /* with no bus the stack tier answers STATUS_ERROR and puts nothing on FDCAN1 */
    reset();
    cfg = make(NULL);
    CHECK(GatewayCm7_Init(&cfg) == GWCM7_OK && GatewayCm7_Running() == 1 && GatewayCm7_StackBound() == 0, "a start without a stack bus");
    host_frame(GW_TARGET_STACKA, 1u, 0x01u, 0u, NULL);
    (void)step();
    host_idle();
    (void)step();
    CHECK(fdcan_adds == 0u && last_tx()[0] == GW_TARGET_STACKA && last_tx()[2] == GW_FRAME_STATUS && last_tx()[4] == GW_STATUS_ERROR, "no bus: STATUS_ERROR and nothing on the bus");

    /* without a counters callback the query is not answered, and the start can be run again */
    reset();
    cfg = make(&bus);
    cfg.error_counters = NULL;
    CHECK(GatewayCm7_Init(&cfg) == GWCM7_OK && GatewayCm7_StackBound() == 1, "a new start after the old one");
    host_frame(GW_TARGET_SELF, 0u, GSELF_QUERY_ERROR_COUNTERS, 0u, NULL);
    (void)step();
    host_idle();
    (void)step();
    CHECK(last_tx()[2] == HOST_LINK_IDLE_TYPE, "no counters callback: no answer");

    /* the field tier (FDCAN2, the tool head): defaults, refusals, order of the start, a request that goes out and its answer, the stop identifiers that never leave */
    reset();
    FDCAN_GlobalTypeDef field_instance = {2};
    FDCAN_HandleTypeDef field_bus = {&field_instance};
    field_handle = &field_bus;
    cfg = make(&bus);
    CHECK(cfg.field_bus == NULL && cfg.field_timeout_ms == 200u, "the field bus is not given by default and its time-out is the one of the file");
    CHECK(GatewayCm7_Init(&cfg) == GWCM7_OK && GatewayCm7_FieldBound() == 0, "without a field bus the gateway runs and the tier is not bound");
    host_frame(GW_TARGET_FIELD, 1u, 0x23u, 1u, &seven);
    (void)step();
    CHECK(GatewayCm7_Gateway()->counters.to_field == 0u && field_adds == 0u, "tier 3 with no bus is dispatched to nothing");

    reset();
    cfg = make(&bus);
    cfg.field_bus = &field_bus;
    cfg.field_timeout_ms = 0u;
    CHECK(GatewayCm7_Init(&cfg) == GWCM7_E_FIELD && GatewayCm7_Running() == 0 && spi_inits == 0u && GatewayCm7_FieldBound() == 0, "a field time-out of 0 refuses the field tier and does not start SPI3");
    cfg.field_timeout_ms = 1001u;
    CHECK(GatewayCm7_Init(&cfg) == GWCM7_E_FIELD, "a field time-out over 1000 is refused");

    reset();
    cfg = make(&bus);
    cfg.field_bus = &field_bus;
    CHECK(GatewayCm7_Init(&cfg) == GWCM7_OK && GatewayCm7_FieldBound() == 1 && GatewayCm7_StackBound() == 1, "a start with both buses");
    CHECK(field_bound_before_spi == 1u, "the field tier was bound before SPI3 started");
    host_frame(GW_TARGET_FIELD, 1u, 0x23u, 1u, &seven);
    field_reply(0x125UL, 0x50u);
    (void)step();
    CHECK(field_adds == 1u && field_tx_seen.Identifier == 0x123UL && field_tx_data[0] == 0x77u && field_tx_seen.DataLength == 1u && fdcan_adds == 0u, "the request went to FDCAN2 on slot << 8 | type and not to FDCAN1");
    CHECK(GatewayCm7_Gateway()->counters.to_field == 1u && GatewayCm7_Gateway()->counters.field_errors == 0u && kicks > 0u, "counted as an answered field request, watchdog kicked while waiting");
    host_idle();
    (void)step();
    CHECK(last_tx()[0] == GW_TARGET_FIELD && last_tx()[1] == 1u && last_tx()[2] == 0x25u && last_tx()[3] == 3u && last_tx()[4] == 0x50u, "the answer of the tool head went back to the host");

    /* the stop identifiers never leave through the gateway: STATUS_ERROR and nothing on the bus */
    host_frame(GW_TARGET_FIELD, 0u, 0x01u, 8u, &seven);
    (void)step();
    host_idle();
    (void)step();
    CHECK(field_adds == 1u && last_tx()[0] == GW_TARGET_FIELD && last_tx()[2] == GW_FRAME_STATUS && last_tx()[4] == GW_STATUS_ERROR, "0x001 is refused with STATUS_ERROR");
    host_frame(GW_TARGET_FIELD, 0u, 0x02u, 8u, &seven);
    (void)step();
    CHECK(field_adds == 1u, "0x002 is not put on the bus either");

    /* a silent tool head: STATUS_ERROR with the slot, never silence */
    host_frame(GW_TARGET_FIELD, 2u, 0x30u, 0u, NULL);
    (void)step();
    host_idle();
    (void)step();
    CHECK(field_adds == 2u && last_tx()[0] == GW_TARGET_FIELD && last_tx()[1] == 2u && last_tx()[2] == GW_FRAME_STATUS && last_tx()[4] == GW_STATUS_ERROR && GatewayCm7_Gateway()->counters.field_errors == 3u, "a silent tool head gives STATUS_ERROR");
    field_handle = NULL;

    if (failures == 0) printf("gateway_cm7 host logic tests passed\n");
    return failures == 0 ? 0 : 1;
}
