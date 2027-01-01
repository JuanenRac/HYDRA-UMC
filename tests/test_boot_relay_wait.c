/* =============================================================================
 * HYDRA-UMC Firmware - tests/test_boot_relay_wait.c
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * The relay of a frame to a slot of the stack bus, against a simulated controller board that confirms whole pages only and sends heartbeats of its own. Time is the
 * tick of the double, which advances by one millisecond for each look at an empty queue. Nothing here runs on a board. */
#include <stdio.h>
#include <string.h>

#include "boot_relay_wait.h"

static int failures;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); failures++; } } while (0)

#define SLOT_BASE (CAN_ID_STACKA_BASE + 2u * STACKA_SLOT_WINDOW)

static uint32_t now_ms;
static struct { uint32_t id; uint32_t dlc; uint8_t data[8]; uint32_t at; } queue[64];
static unsigned queued, taken, transmitted;
static uint32_t data_frames;

static void board_sends(uint8_t offset, uint32_t delay_ms, uint8_t first)
{
    queue[queued % 64].id = SLOT_BASE + offset;
    queue[queued % 64].dlc = 1;
    memset(queue[queued % 64].data, 0, 8);
    queue[queued % 64].data[0] = first;
    queue[queued % 64].at = now_ms + delay_ms;
    queued++;
}

uint32_t HAL_GetTick(void) { return now_ms; }
HAL_StatusTypeDef HAL_IWDG_Refresh(IWDG_HandleTypeDef *hiwdg) { (void)hiwdg; return HAL_OK; }
uint32_t HAL_FDCAN_GetTxFifoFreeLevel(FDCAN_HandleTypeDef *h) { (void)h; return 8u; }
HAL_StatusTypeDef HAL_FDCAN_AddMessageToTxFifoQ(FDCAN_HandleTypeDef *h, FDCAN_TxHeaderTypeDef *header, uint8_t *data)
{
    (void)h; (void)data;
    transmitted++;
    if (header->Identifier == SLOT_BASE + OFS_DATA && (++data_frames % 256u) == 0u) board_sends(OFS_PAGE_ACK, 30u, 0u);
    return HAL_OK;
}
uint32_t HAL_FDCAN_GetRxFifoFillLevel(FDCAN_HandleTypeDef *h, uint32_t fifo)
{
    (void)h; (void)fifo;
    if (taken < queued && queue[taken % 64].at <= now_ms) return 1u;
    now_ms++;
    return 0u;
}
HAL_StatusTypeDef HAL_FDCAN_GetRxMessage(FDCAN_HandleTypeDef *h, uint32_t fifo, FDCAN_RxHeaderTypeDef *header, uint8_t *data)
{
    (void)h; (void)fifo;
    if (taken >= queued) return HAL_ERROR;
    header->Identifier = queue[taken % 64].id;
    header->IdType = FDCAN_STANDARD_ID;
    header->RxFrameType = FDCAN_DATA_FRAME;
    header->DataLength = queue[taken % 64].dlc;
    memcpy(data, queue[taken % 64].data, 8);
    taken++;
    return HAL_OK;
}

static SpiOtaFrame_t exchange(uint8_t type, uint8_t dlc, uint8_t first)
{
    static FDCAN_HandleTypeDef can;
    static IWDG_HandleTypeDef watchdog;
    SpiOtaFrame_t in, out;
    FDCAN_TxHeaderTypeDef header;
    uint8_t data[8] = {0};
    memset(&in, 0, sizeof in);
    memset(&out, 0, sizeof out);
    memset(&header, 0, sizeof header);
    in.frame_type = type;
    in.dlc = dlc;
    in.payload[0] = first;
    header.Identifier = SLOT_BASE + type;
    out.frame_type = OFS_STATUS;
    out.dlc = 1;
    out.payload[0] = STATUS_ERROR;
    BootRelay_Exchange(&can, &watchdog, SLOT_BASE, &in, &header, data, &out);
    return out;
}

int main(void)
{
    /* a page of 2 KB: 256 data frames and the poll for the acknowledgement, well under 2 s; the gateway used to wait 200 ms after each frame (51 s) */
    const uint32_t start = now_ms;
    for (unsigned i = 0; i < 256u; i++) (void)exchange(OFS_DATA, 8, 0x55);
    board_sends(OFS_HEARTBEAT, 0u, STATUS_RECEIVING); /* a heartbeat in between is not the acknowledgement */
    SpiOtaFrame_t ack = exchange(OFS_POLL_STATUS, 1, OFS_PAGE_ACK);
    CHECK(ack.frame_type == OFS_PAGE_ACK);
    CHECK(now_ms - start < 2000u);

    /* a query takes its own answer only: a heartbeat of the slot heard first is skipped */
    taken = queued;
    board_sends(OFS_HEARTBEAT, 1u, STATUS_LISTENING);
    board_sends(OFS_VERSION_RESPONSE, 2u, 1u);
    {
        /* both are heard after the request went out: nothing due yet is dropped before it */
        SpiOtaFrame_t version = exchange(OFS_QUERY_VERSION, 1, 0);
        CHECK(version.frame_type == OFS_VERSION_RESPONSE);
    }

    /* a board that is still verifying is not an error: the host is told there is nothing yet and asks again */
    taken = queued;
    SpiOtaFrame_t end = exchange(OFS_END_UPDATE, 8, 0);
    CHECK(end.frame_type == BOOT_RELAY_NOTHING);
    SpiOtaFrame_t poll = exchange(OFS_POLL_STATUS, 1, OFS_STATUS);
    CHECK(poll.frame_type == BOOT_RELAY_NOTHING);
    /* a query nobody answers is still reported as such */
    SpiOtaFrame_t silent = exchange(OFS_QUERY_ERROR_COUNTERS, 1, 0);
    CHECK(silent.frame_type == OFS_STATUS && silent.payload[0] == STATUS_ERROR);

    /* a POLL_STATUS transmits nothing */
    const unsigned before = transmitted;
    (void)exchange(OFS_POLL_STATUS, 1, OFS_STATUS);
    CHECK(transmitted == before);

    CHECK(BootRelay_Answers(OFS_POLL_STATUS, OFS_STATUS, OFS_HEARTBEAT) == 1);
    CHECK(BootRelay_Answers(OFS_QUERY_VERSION, 0, OFS_HEARTBEAT) == 0);
    CHECK(BootRelay_Answers(OFS_AXIS_STATUS, 0, OFS_AXIS_STATUS_RESPONSE) == 1);
    CHECK(BootRelay_Answers(OFS_RELAY_RECV, 0, OFS_RELAY_RECV_RESPONSE) == 1);

    if (failures == 0) printf("boot_relay_wait host logic tests passed\n");
    return failures != 0;
}
