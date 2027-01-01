/* =============================================================================
 * HYDRA-UMC - boot_relay_wait.h
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * ============================================================================= */
/* Which frame of a controller board answers a frame the gateway relays to it. A board does not answer a piece of an image one by one (only a whole page), so the
 * gateway does not wait after such a piece; and a heartbeat of the slot is never taken for the answer to something else. tests/test_boot_relay_wait.c runs it. */
#ifndef HYDRA_UMC_BOOT_RELAY_WAIT_H
#define HYDRA_UMC_BOOT_RELAY_WAIT_H

#include <stdint.h>

#include <string.h>

#include "bootloader_common.h" /* OFS_*, SpiOtaFrame_t */
#include "dlc_to_fdcan_data_length.h"

#ifndef OFS_AXIS_STATUS
#define OFS_AXIS_STATUS 0x10 /* answered with OFS_AXIS_STATUS_RESPONSE */
#endif
#define BOOT_RELAY_ANSWER_MS 200u /* the longest wait for the answer of a slot, well inside the watchdog window */
#define BOOT_RELAY_ROOM_MS   20u  /* the longest wait for a free transmit element */
#define BOOT_RELAY_NOTHING   0xFFu /* the frame type of "nothing to report": the host ignores it and asks again */

/* 1 for the frames a board takes without answering. */
static inline uint8_t BootRelay_HasNoAnswer(uint8_t sent)
{
    return (uint8_t)(sent == OFS_DATA || sent == OFS_HMAC_CHUNK || sent == OFS_IMAGE_HEADER || sent == OFS_DOWNGRADE_TOKEN ||
                     sent == OFS_RELAY_SEND || sent == OFS_ENTER_BOOTLOADER || sent == OFS_AUTHORIZE_DOWNGRADE || sent == OFS_CONFIRM_HEALTHY);
}

/* 1 when a frame of type `heard` from the slot answers the request `sent`. `wanted` is the frame type a POLL_STATUS asks for (0 when it says none). */
static inline uint8_t BootRelay_Answers(uint8_t sent, uint8_t wanted, uint8_t heard)
{
    switch (sent) {
    case OFS_POLL_STATUS:
        if (wanted == 0u) return (uint8_t)(heard != OFS_HEARTBEAT);
        if (wanted == OFS_STATUS) return (uint8_t)(heard == OFS_STATUS || heard == OFS_HEARTBEAT); /* a heartbeat carries the status too */
        return (uint8_t)(heard == wanted);
    case OFS_QUERY_VERSION:            return (uint8_t)(heard == OFS_VERSION_RESPONSE);
    case OFS_QUERY_ERROR_COUNTERS:     return (uint8_t)(heard == OFS_ERROR_COUNTERS_RESPONSE);
    case OFS_DOWNGRADE_NONCE_REQUEST:  return (uint8_t)(heard == OFS_DOWNGRADE_NONCE_RESPONSE);
    case OFS_BACKUP_READ_REQUEST:      return (uint8_t)(heard == OFS_BACKUP_READ_RESPONSE);
    case OFS_AXIS_STATUS:              return (uint8_t)(heard == OFS_AXIS_STATUS_RESPONSE);
    case OFS_RELAY_RECV:               return (uint8_t)(heard == OFS_RELAY_RECV_RESPONSE);
    case OFS_START_UPDATE:
    case OFS_END_UPDATE:               return (uint8_t)(heard == OFS_STATUS);
    default:                           return (uint8_t)(heard != OFS_HEARTBEAT);
    }
}

/* Puts the frame of `in` on the stack bus (unless it is a POLL_STATUS, which only listens) and fills frame_type, dlc and payload of `out`, which the caller has
 * already addressed and set to STATUS_ERROR ("the slot did not answer"). */
static inline void BootRelay_Exchange(FDCAN_HandleTypeDef *can, IWDG_HandleTypeDef *watchdog, uint32_t slot_base, const SpiOtaFrame_t *in, FDCAN_TxHeaderTypeDef *header,
                                      uint8_t data[8], SpiOtaFrame_t *out)
{
    FDCAN_RxHeaderTypeDef rx;
    uint8_t rx_data[8];
    const uint8_t sent = in->frame_type;
    const uint8_t wanted = (uint8_t)((sent == OFS_POLL_STATUS && in->dlc >= 1u) ? in->payload[0] : 0u);

    if (sent != OFS_POLL_STATUS) {
        while (HAL_FDCAN_GetRxFifoFillLevel(can, FDCAN_RX_FIFO0) > 0) { /* nothing heard before this request can answer it, and a full FIFO would lose the answer */
            if (HAL_FDCAN_GetRxMessage(can, FDCAN_RX_FIFO0, &rx, rx_data) != HAL_OK) break;
        }
        const uint32_t room_start = HAL_GetTick();
        while (HAL_FDCAN_GetTxFifoFreeLevel(can) == 0 && (HAL_GetTick() - room_start) < BOOT_RELAY_ROOM_MS) { /* a piece of an image must not be dropped */
            HAL_IWDG_Refresh(watchdog);
        }
        if (HAL_FDCAN_GetTxFifoFreeLevel(can) == 0 || HAL_FDCAN_AddMessageToTxFifoQ(can, header, data) != HAL_OK) return; /* STATUS_ERROR: it did not go out */
    }
    if (BootRelay_HasNoAnswer(sent)) {
        out->frame_type = BOOT_RELAY_NOTHING;
        out->dlc = 0u;
        return;
    }

    const uint32_t wait_start = HAL_GetTick();
    while ((HAL_GetTick() - wait_start) < BOOT_RELAY_ANSWER_MS) {
        HAL_IWDG_Refresh(watchdog);
        if (HAL_FDCAN_GetRxFifoFillLevel(can, FDCAN_RX_FIFO0) == 0) continue;
        if (HAL_FDCAN_GetRxMessage(can, FDCAN_RX_FIFO0, &rx, rx_data) != HAL_OK) continue;
        if (rx.RxFrameType != FDCAN_DATA_FRAME || rx.IdType != FDCAN_STANDARD_ID || rx.Identifier < slot_base || rx.Identifier >= slot_base + STACKA_SLOT_WINDOW) continue;
        const uint8_t heard = (uint8_t)(rx.Identifier - slot_base);
        if (!BootRelay_Answers(sent, wanted, heard)) continue; /* a heartbeat or another message of the slot */
        out->frame_type = heard;
        out->dlc = (uint8_t)FdcanDataLengthToDlc(rx.DataLength); /* the HAL already shifted the field down */
        memcpy(out->payload, rx_data, 8);
        return;
    }
    if (sent == OFS_POLL_STATUS || sent == OFS_START_UPDATE || sent == OFS_END_UPDATE) { /* the board may still be erasing or verifying: not an error yet */
        out->frame_type = BOOT_RELAY_NOTHING;
        out->dlc = 0u;
    }
}

#endif /* HYDRA_UMC_BOOT_RELAY_WAIT_H */
