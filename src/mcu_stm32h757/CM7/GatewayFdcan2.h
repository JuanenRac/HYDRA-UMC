/* =============================================================================
 * HYDRA-UMC - src/mcu_stm32h757/CM7/GatewayFdcan2.h
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * The binding of the `field` tier of the gateway of the CM7 (Common/gateway_field.h) to FDCAN2, the bus of the tool head: it gives the operations of that header the HAL calls that
 * queue a Classic CAN frame, take one from RX FIFO0 and read the tick. OFF by default: with HYDRA_GATEWAY_FDCAN2 0 (as it ships) GatewayFdcan2.c compiles to an empty unit. It does
 * not start FDCAN2 (bit timing, filter and clock stay with the start-up stage of the field bus, Cm7Bringup.h, which has to run before): the caller hands it a peripheral that is
 * already started and the time-out of the wait from config/gateway.cfg. Not run on a board: the exchange with a tool head on the field bus remains.
 * ========================================================================== */
#ifndef HYDRA_UMC_GATEWAY_FDCAN2_H
#define HYDRA_UMC_GATEWAY_FDCAN2_H

#ifndef HYDRA_GATEWAY_FDCAN2
#define HYDRA_GATEWAY_FDCAN2 0
#endif

#if HYDRA_GATEWAY_FDCAN2

#include "stm32h7xx_hal.h"
#include "gateway_field.h"

/* Binds the field tier to an FDCAN2 that is already started. `kick` (may be NULL) is called on every turn of the wait. Returns the object to hand to the gateway as the context of
 * GatewayField_Exchange, or NULL when the peripheral is missing or the time-out is outside 1..1000 ms. */
GatewayField_t *GatewayFdcan2_Bind(FDCAN_HandleTypeDef *hfdcan, uint32_t timeout_ms, void (*kick)(void));

#endif /* HYDRA_GATEWAY_FDCAN2 */

#endif /* HYDRA_UMC_GATEWAY_FDCAN2_H */
