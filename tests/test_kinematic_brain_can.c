/* =============================================================================
 * HYDRA-UMC Firmware - tests/test_kinematic_brain_can.c
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * The set-up of FDCAN1 by the CM4 application, against a double of the peripheral that behaves like the chip: a filter programmed past the reserved list is never
 * matched, so its frames are rejected. Nothing here runs on a board. */
#include <stdio.h>
#include <string.h>

#include "KinematicBrainCan.h"
#include "bootloader_common.h"
#include "estop_can.h"
#include "platform_profile.h"
#include "zones_frame.h"

#ifndef HYDRA_FDCAN1_KERNEL_CLOCK_EXPLICIT
#define HYDRA_FDCAN1_KERNEL_CLOCK_EXPLICIT 1
#endif

static int failures;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); failures++; } } while (0)

FDCAN_GlobalTypeDef host_fdcan1_registers;

static uint32_t now_ms;
static FDCAN_InitTypeDef seen_init;
static FDCAN_FilterTypeDef filters[8];
static uint8_t filter_set[8];
static int fdcan_inits, clock_calls, clock_calls_before_init;
static RCC_PeriphCLKInitTypeDef seen_clock;

typedef struct { uint32_t id; uint8_t dlc; uint8_t data[8]; } frame_t;
static frame_t fifo[16];
static int fifo_head, fifo_count;

void HAL_GPIO_Init(GPIO_TypeDef *port, GPIO_InitTypeDef *init) { (void)port; (void)init; }
void HAL_GPIO_WritePin(GPIO_TypeDef *port, uint32_t pin, int state) { (void)port; (void)pin; (void)state; }
uint32_t HAL_GetTick(void) { return now_ms; }
void HAL_Delay(uint32_t ms) { now_ms += ms; }
void __disable_irq(void) {}
HAL_StatusTypeDef HAL_RCCEx_PeriphCLKConfig(RCC_PeriphCLKInitTypeDef *clock) { clock_calls++; seen_clock = *clock; return HAL_OK; }
HAL_StatusTypeDef HAL_FDCAN_Init(FDCAN_HandleTypeDef *hfdcan) { fdcan_inits++; clock_calls_before_init = clock_calls; seen_init = hfdcan->Init; return HAL_OK; }
HAL_StatusTypeDef HAL_FDCAN_ConfigFilter(FDCAN_HandleTypeDef *hfdcan, FDCAN_FilterTypeDef *filter)
{
    (void)hfdcan;
    if (filter->FilterIndex < 8u) { filters[filter->FilterIndex] = *filter; filter_set[filter->FilterIndex] = 1; }
    return HAL_OK; /* the HAL does not check the index against the list either */
}
HAL_StatusTypeDef HAL_FDCAN_ConfigGlobalFilter(FDCAN_HandleTypeDef *h, uint32_t a, uint32_t b, uint32_t c, uint32_t d) { (void)h; (void)a; (void)b; (void)c; (void)d; return HAL_OK; }
HAL_StatusTypeDef HAL_FDCAN_Start(FDCAN_HandleTypeDef *hfdcan) { (void)hfdcan; return HAL_OK; }
HAL_StatusTypeDef HAL_FDCAN_AddMessageToTxFifoQ(FDCAN_HandleTypeDef *h, FDCAN_TxHeaderTypeDef *header, uint8_t *data) { (void)h; (void)header; (void)data; return HAL_OK; }
uint32_t HAL_FDCAN_GetRxFifoFillLevel(FDCAN_HandleTypeDef *h, uint32_t f) { (void)h; (void)f; return (uint32_t)fifo_count; }
HAL_StatusTypeDef HAL_FDCAN_GetRxMessage(FDCAN_HandleTypeDef *h, uint32_t f, FDCAN_RxHeaderTypeDef *header, uint8_t *data)
{
    (void)h; (void)f;
    if (fifo_count == 0) return HAL_ERROR;
    header->Identifier = fifo[fifo_head].id;
    header->IdType = FDCAN_STANDARD_ID;
    header->RxFrameType = FDCAN_DATA_FRAME;
    header->DataLength = fifo[fifo_head].dlc;
    memcpy(data, fifo[fifo_head].data, 8);
    fifo_head = (fifo_head + 1) % 16;
    fifo_count--;
    return HAL_OK;
}

static int accepted(uint32_t id)
{
    for (uint32_t i = 0; i < seen_init.StdFiltersNbr && i < 8u; i++) {
        if (filter_set[i] && (id & filters[i].FilterID2) == (filters[i].FilterID1 & filters[i].FilterID2)) return 1;
    }
    return 0;
}

static void on_the_bus(uint32_t id, const uint8_t *data, uint8_t dlc)
{
    if (!accepted(id) || fifo_count == 16) return;
    frame_t *slot = &fifo[(fifo_head + fifo_count) % 16];
    slot->id = id;
    slot->dlc = dlc;
    memset(slot->data, 0, 8);
    memcpy(slot->data, data, dlc);
    fifo_count++;
}

static void heartbeat(uint16_t sequence)
{
    uint8_t d[8] = {ZONES_KIND_HEARTBEAT, ZONES_VERSION, 0, 0, 0, 0, 0, 0};
    d[2] = (uint8_t)sequence;
    d[3] = (uint8_t)(sequence >> 8);
    d[7] = Zones_Crc8(d, 7u);
    on_the_bus(ZONES_CAN_ID, d, 8);
}

int main(void)
{
    KinematicBrainCan_Init();
    CHECK(fdcan_inits == 1);

    /* every filter that is programmed is inside the reserved list */
    for (uint32_t i = 0; i < 8u; i++) {
        if (filter_set[i]) CHECK(i < seen_init.StdFiltersNbr);
    }
    CHECK(seen_init.StdFiltersNbr == (HYDRA_ZONES_CAN_FILTER ? 3u : 2u));

#if defined(HYDRA_PLATFORM_H745) && HYDRA_FDCAN1_KERNEL_CLOCK_EXPLICIT
    CHECK(clock_calls_before_init == 1);
    CHECK(seen_clock.PeriphClockSelection == RCC_PERIPHCLK_FDCAN);
    CHECK(seen_clock.FdcanClockSelection == RCC_FDCANCLKSOURCE_PLL2);
    CHECK(seen_clock.PLL2.PLL2M != 0u && seen_clock.PLL2.PLL2Q != 0u);
    if (seen_clock.PLL2.PLL2M != 0u && seen_clock.PLL2.PLL2Q != 0u) {
        CHECK(64000000UL / seen_clock.PLL2.PLL2M * seen_clock.PLL2.PLL2N / seen_clock.PLL2.PLL2Q == HYDRA_STACK_BUS_KERNEL_CLOCK_HZ);
    }
#else
    CHECK(clock_calls == 0);
#endif

    /* the stop can be released: with the zones filter on, the heartbeat of the zones service has to reach the brain */
    uint16_t sequence = 0;
    now_ms += 10;
    heartbeat(++sequence);
    KinematicBrainCan_EstopPoll();
    CHECK(KinematicBrainCan_EstopRequestRelease(0x01) == 1);
    for (int step = 0; step < 20; step++) {
        now_ms += 5;
        heartbeat(++sequence);
        const uint8_t ready[4] = {ESTOP_STATE_READY, 0, 0, 0};
        on_the_bus(CAN_ID_STACKA_BASE + OFS_ESTOP_STATE, ready, 4);
        KinematicBrainCan_EstopPoll();
    }
    CHECK(KinematicBrainCan_EstopStatus(NULL, NULL) == 0);

    if (failures == 0) printf("kinematic_brain_can host logic tests passed\n");
    return failures != 0;
}
