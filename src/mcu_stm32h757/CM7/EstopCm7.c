/* =============================================================================
 * HYDRA-UMC - src/mcu_stm32h757/CM7/EstopCm7.c
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * The stop emitter of the CM7; see EstopCm7.h. The sequence of the CM7 is: the requests made on this core, then what the bus said, then the decision and the frames that are due.
 * ========================================================================== */
#include "EstopCm7.h"

#if HYDRA_ESTOP_CM7

#include <string.h>

#include "fdcan_plan.h"

static EstopCm7Config g_cfg;
static EstopEmit_t g_emit;
static EstopMailboxPort g_port;
static EstopCm7Counters g_counters;
static int g_running;

static int EstopCm7_Query(void *ctx, const EstopQuery *q, EstopReply *out)
{
    (void)ctx;
    if (g_cfg.mailbox_busy != NULL && *g_cfg.mailbox_busy != 0u) return 0; /* the gateway is using the mailbox: no answer this time, the freshness decides */
    return EstopLink_QueryMailbox(&g_port, q, out);
}

static uint8_t EstopCm7_Line(void *ctx)
{
    (void)ctx;
    return HAL_GPIO_ReadPin(HYDRA_ESTOP_LINE_CM7_PORT, HYDRA_ESTOP_LINE_CM7_PIN) == GPIO_PIN_SET ? 1u : 0u;
}

static int EstopCm7_Send(void *ctx, const uint8_t frame[8])
{
    (void)ctx;
    if (HAL_FDCAN_GetTxFifoFreeLevel(g_cfg.bus) == 0u) return 0;
    FDCAN_TxHeaderTypeDef header;
    header.Identifier = FDCP_ESTOP_ID;
    header.IdType = FDCAN_STANDARD_ID;
    header.TxFrameType = FDCAN_DATA_FRAME;
    header.DataLength = 8u;
    header.ErrorStateIndicator = FDCAN_ESI_ACTIVE;
    header.BitRateSwitch = FDCAN_BRS_OFF;
    header.FDFormat = FDCAN_CLASSIC_CAN;
    header.TxEventFifoControl = FDCAN_NO_TX_EVENTS;
    header.MessageMarker = 0u;
    uint8_t copy[8];
    memcpy(copy, frame, 8u);
    return HAL_FDCAN_AddMessageToTxFifoQ(g_cfg.bus, &header, copy) == HAL_OK;
}

static void EstopCm7_Receive(uint32_t now_ms)
{
    for (uint32_t i = 0; i < ESTOPCM7_RX_PER_STEP; i++) {
        if (HAL_FDCAN_GetRxFifoFillLevel(g_cfg.bus, FDCAN_RX_FIFO1) == 0u) return;
        FDCAN_RxHeaderTypeDef header;
        uint8_t data[8] = {0};
        if (HAL_FDCAN_GetRxMessage(g_cfg.bus, FDCAN_RX_FIFO1, &header, data) != HAL_OK) return;
        if (header.RxFrameType != FDCAN_DATA_FRAME || header.IdType != FDCAN_STANDARD_ID) {
            g_counters.rx_ignored++;
            continue;
        }
        const uint8_t dlc = header.DataLength > 8u ? 8u : (uint8_t)header.DataLength;
        if (header.Identifier == FDCP_ESTOP_ID) {
            g_counters.rx_frames++;
            EstopEmit_OnFrame(&g_emit, now_ms, data, dlc); /* a frame that is not well formed stops, as every frame of the stop family */
        } else if ((header.Identifier & FDCP_ESTOP_STATE_MASK) == FDCP_ESTOP_STATE_ID) {
            g_counters.rx_states++;
            EstopEmit_OnSlotState(&g_emit, (uint8_t)((header.Identifier - FDCP_ESTOP_STATE_ID) / FDCP_STACKA_SLOT_WINDOW), data, dlc);
        } else {
            g_counters.rx_ignored++;
        }
    }
}

EstopCm7Status EstopCm7_Init(const EstopCm7Config *cfg, uint32_t now_ms)
{
    static const EstopEmitOps ops = {EstopCm7_Query, EstopCm7_Line, EstopCm7_Send};
    g_running = 0;
    memset(&g_counters, 0, sizeof g_counters);
    if (cfg == NULL || cfg->ipc == NULL || cfg->mailbox == NULL) return ESTOPCM7_E_ARGS;
    if (cfg->bus == NULL) return ESTOPCM7_E_BUS;
    g_cfg = *cfg;
    g_port.ops = cfg->ipc;
    g_port.ops_ctx = cfg->ipc_ctx;
    g_port.mailbox = cfg->mailbox;
    g_port.cmd_sequence = 0u;

    HYDRA_ESTOP_LINE_CM7_CLOCK_ENABLE;
    GPIO_InitTypeDef gpio = {0};
    gpio.Pin = HYDRA_ESTOP_LINE_CM7_PIN;
    gpio.Mode = GPIO_MODE_INPUT;
    gpio.Pull = GPIO_PULLDOWN; /* a line that nobody drives says stopped */
    gpio.Speed = GPIO_SPEED_FREQ_LOW;
    HAL_GPIO_Init(HYDRA_ESTOP_LINE_CM7_PORT, &gpio);

    if (!EstopEmit_Init(&g_emit, &ops, NULL, now_ms, ESTOPLINK_POLL_MS_DEFAULT, ESTOPLINK_STALE_MS_DEFAULT)) return ESTOPCM7_E_ARGS;
    g_running = 1;
    return ESTOPCM7_OK;
}

void EstopCm7_Step(uint32_t now_ms)
{
    if (!g_running) return;
    if (g_cfg.pump != NULL) g_cfg.pump(now_ms);
    EstopCm7_Receive(now_ms);
    EstopEmit_Step(&g_emit, now_ms);
}

int EstopCm7_RequestTrip(void *ctx, uint8_t reason, uint32_t now_ms)
{
    (void)ctx;
    if (!g_running) return 0;
    EstopEmit_RequestTrip(&g_emit, now_ms, reason);
    return 1;
}

const EstopEmit_t *EstopCm7_Emitter(void)
{
    return g_running ? &g_emit : NULL;
}

const EstopCm7Counters *EstopCm7_Counters(void)
{
    return &g_counters;
}

#endif /* HYDRA_ESTOP_CM7 */
