/* =============================================================================
 * HYDRA-UMC - src/mcu_stm32h757/CM7/GatewayFdcan2.c
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * FDCAN2 operations of the field tier of the gateway; see GatewayFdcan2.h and Common/gateway_field.h. The frames are Classic CAN with a standard id, as on the downlink of the
 * controller board of the G474; a received frame that is not a standard data frame is taken out of the FIFO and ignored.
 * ========================================================================== */
#include "GatewayFdcan2.h"

#if HYDRA_GATEWAY_FDCAN2

static FDCAN_HandleTypeDef *g_field_fdcan;
static void (*g_field_kick)(void);
static GatewayField_t g_field;

static int GatewayFdcan2_Tx(void *ctx, uint32_t id, const uint8_t *data, uint8_t dlc)
{
    (void)ctx;
    if (HAL_FDCAN_GetTxFifoFreeLevel(g_field_fdcan) == 0u) return 0;
    FDCAN_TxHeaderTypeDef header;
    header.Identifier = id;
    header.IdType = FDCAN_STANDARD_ID;
    header.TxFrameType = FDCAN_DATA_FRAME;
    header.DataLength = dlc > 8u ? 8u : dlc; /* the same plain code as the binding of FDCAN1 */
    header.ErrorStateIndicator = FDCAN_ESI_ACTIVE;
    header.BitRateSwitch = FDCAN_BRS_OFF;
    header.FDFormat = FDCAN_CLASSIC_CAN;
    header.TxEventFifoControl = FDCAN_NO_TX_EVENTS;
    header.MessageMarker = 0u;
    uint8_t copy[8];
    for (unsigned i = 0; i < 8u; i++) copy[i] = data[i];
    return HAL_FDCAN_AddMessageToTxFifoQ(g_field_fdcan, &header, copy) == HAL_OK;
}

static int GatewayFdcan2_Rx(void *ctx, uint32_t *id, uint8_t *data, uint8_t *dlc)
{
    (void)ctx;
    if (HAL_FDCAN_GetRxFifoFillLevel(g_field_fdcan, FDCAN_RX_FIFO0) == 0u) return 0;
    FDCAN_RxHeaderTypeDef header;
    if (HAL_FDCAN_GetRxMessage(g_field_fdcan, FDCAN_RX_FIFO0, &header, data) != HAL_OK) return 0;
    if (header.RxFrameType != FDCAN_DATA_FRAME || header.IdType != FDCAN_STANDARD_ID) return 0;
    *id = header.Identifier;
    *dlc = header.DataLength > 8u ? 8u : (uint8_t)header.DataLength; /* already the plain 4-bit code */
    return 1;
}

static uint32_t GatewayFdcan2_Now(void *ctx)
{
    (void)ctx;
    return HAL_GetTick();
}

static void GatewayFdcan2_Kick(void *ctx)
{
    (void)ctx;
    if (g_field_kick != NULL) g_field_kick();
}

GatewayField_t *GatewayFdcan2_Bind(FDCAN_HandleTypeDef *hfdcan, uint32_t timeout_ms, void (*kick)(void))
{
    static const GatewayCanOps ops = {GatewayFdcan2_Tx, GatewayFdcan2_Rx, GatewayFdcan2_Now, GatewayFdcan2_Kick};
    if (hfdcan == NULL) return NULL;
    if (!GatewayField_Init(&g_field, &ops, NULL, timeout_ms)) return NULL;
    g_field_fdcan = hfdcan;
    g_field_kick = kick;
    return &g_field;
}

#endif /* HYDRA_GATEWAY_FDCAN2 */
