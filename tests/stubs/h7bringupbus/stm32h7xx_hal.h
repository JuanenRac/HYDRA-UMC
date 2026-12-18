/* =============================================================================
 * HYDRA-UMC Firmware - Host test stand-in for the STM32H7 HAL header (the start-up of the CM7 with its two buses)
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * The registers of the clock set-up and of the SDRAM (tests/stubs/h7bringup) and just enough of the HAL of the pins, FDCAN1 and I2C4 for the list of start-up stages
 * (src/mcu_stm32h757/CM7/Cm7Bringup.c) to build the clock, the memory, the stack bus (Fdcan1Start.c) and the bus of the F-RAM (FramI2c4.c) into one program. The functions are
 * declared here and defined by the test, which plays the pins and the peripherals and records what the stages wrote.
 */
#ifndef HYDRA_UMC_HOST_STUB_H7_BRINGUP_BUS_HAL_H
#define HYDRA_UMC_HOST_STUB_H7_BRINGUP_BUS_HAL_H

#include "../h7bringup/stm32h7xx_hal.h"

typedef enum { HAL_OK = 0, HAL_ERROR = 1, HAL_BUSY = 2, HAL_TIMEOUT = 3 } HAL_StatusTypeDef;

#define DISABLE 0U
#define ENABLE 1U

typedef struct { int port_id; } GPIO_TypeDef;
typedef struct { int instance_id; } I2C_TypeDef;
typedef struct { int instance_id; } FDCAN_GlobalTypeDef;

typedef struct {
    uint32_t Pin, Mode, Pull, Speed, Alternate;
} GPIO_InitTypeDef;

typedef struct {
    uint32_t Timing, OwnAddress1, AddressingMode, DualAddressMode, OwnAddress2, GeneralCallMode, NoStretchMode;
} I2C_InitTypeDef;

typedef struct {
    I2C_TypeDef *Instance;
    I2C_InitTypeDef Init;
} I2C_HandleTypeDef;

typedef struct {
    uint32_t FrameFormat, Mode, AutoRetransmission, TransmitPause, ProtocolException;
    uint32_t NominalPrescaler, NominalSyncJumpWidth, NominalTimeSeg1, NominalTimeSeg2;
    uint32_t DataPrescaler, DataSyncJumpWidth, DataTimeSeg1, DataTimeSeg2;
    uint32_t StdFiltersNbr, ExtFiltersNbr, MessageRAMOffset;
    uint32_t RxFifo0ElmtsNbr, RxFifo0ElmtSize, RxFifo1ElmtsNbr, RxFifo1ElmtSize, RxBuffersNbr, TxEventsNbr, TxBuffersNbr, TxFifoQueueElmtsNbr, TxFifoQueueMode, TxElmtSize;
} FDCAN_InitTypeDef;

typedef struct {
    FDCAN_GlobalTypeDef *Instance;
    FDCAN_InitTypeDef Init;
} FDCAN_HandleTypeDef;

typedef struct { uint32_t IdType, FilterIndex, FilterType, FilterConfig, FilterID1, FilterID2; } FDCAN_FilterTypeDef;
typedef struct { uint32_t TxErrorCnt, RxErrorCnt, RxErrorPassive, ErrorLogging; } FDCAN_ErrorCountersTypeDef;

extern GPIO_TypeDef stub_gpiob;
extern GPIO_TypeDef stub_gpiod;
extern I2C_TypeDef stub_i2c4;
extern FDCAN_GlobalTypeDef stub_fdcan1;
extern FDCAN_GlobalTypeDef stub_fdcan2;
#define GPIOB (&stub_gpiob)
#define GPIOD (&stub_gpiod)
#define I2C4 (&stub_i2c4)
#define FDCAN1 (&stub_fdcan1)
#define FDCAN2 (&stub_fdcan2)

#define GPIO_PIN_8 (1u << 8)
#define GPIO_PIN_9 (1u << 9)
#define GPIO_PIN_12 (1u << 12)
#define GPIO_PIN_13 (1u << 13)
#define GPIO_MODE_AF_PP 2u
#define GPIO_MODE_AF_OD 18u
#define GPIO_NOPULL 0u
#define GPIO_SPEED_FREQ_LOW 0u
#define GPIO_AF4_I2C4 4u
#define GPIO_AF9_FDCAN1 9u
#define GPIO_AF9_FDCAN2 9u

#define I2C_ADDRESSINGMODE_7BIT 1u
#define I2C_DUALADDRESS_DISABLE 0u
#define I2C_GENERALCALL_DISABLE 0u
#define I2C_NOSTRETCH_DISABLE 0u
#define I2C_MEMADD_SIZE_16BIT 2u

#define FDCAN_FRAME_CLASSIC 0x00000000U
#define FDCAN_MODE_NORMAL 0x00000000U
#define FDCAN_DATA_BYTES_8 0x00000004U
#define FDCAN_TX_FIFO_OPERATION 0x00000000U
#define FDCAN_STANDARD_ID 0x00000000U
#define FDCAN_FILTER_MASK 0x00000002U
#define FDCAN_FILTER_TO_RXFIFO0 0x00000001U
#define FDCAN_FILTER_TO_RXFIFO1 0x00000002U
#define FDCAN_REJECT 0x00000001U
#define FDCAN_REJECT_REMOTE 0x00000001U

/* which clock was switched on: the test counts them */
#define STUB_CLOCK_GPIOB 10
#define STUB_CLOCK_FDCAN 11
#define STUB_CLOCK_GPIOD 12
#define STUB_CLOCK_I2C4 13
#define __HAL_RCC_GPIOB_CLK_ENABLE() stub_clock_enable(STUB_CLOCK_GPIOB)
#define __HAL_RCC_FDCAN_CLK_ENABLE() stub_clock_enable(STUB_CLOCK_FDCAN)
#define __HAL_RCC_GPIOD_CLK_ENABLE() stub_clock_enable(STUB_CLOCK_GPIOD)
#define __HAL_RCC_I2C4_CLK_ENABLE() stub_clock_enable(STUB_CLOCK_I2C4)

void HAL_GPIO_Init(GPIO_TypeDef *port, GPIO_InitTypeDef *init);
HAL_StatusTypeDef HAL_I2C_Init(I2C_HandleTypeDef *hi2c);
HAL_StatusTypeDef HAL_I2C_Mem_Read(I2C_HandleTypeDef *hi2c, uint16_t device, uint16_t memory_address, uint16_t memory_size, uint8_t *data, uint16_t size, uint32_t timeout);
HAL_StatusTypeDef HAL_I2C_Mem_Write(I2C_HandleTypeDef *hi2c, uint16_t device, uint16_t memory_address, uint16_t memory_size, uint8_t *data, uint16_t size, uint32_t timeout);
HAL_StatusTypeDef HAL_FDCAN_Init(FDCAN_HandleTypeDef *hfdcan);
HAL_StatusTypeDef HAL_FDCAN_ConfigFilter(FDCAN_HandleTypeDef *hfdcan, FDCAN_FilterTypeDef *filter);
HAL_StatusTypeDef HAL_FDCAN_ConfigGlobalFilter(FDCAN_HandleTypeDef *hfdcan, uint32_t non_matching_std, uint32_t non_matching_ext, uint32_t reject_remote_std, uint32_t reject_remote_ext);
HAL_StatusTypeDef HAL_FDCAN_Start(FDCAN_HandleTypeDef *hfdcan);
HAL_StatusTypeDef HAL_FDCAN_GetErrorCounters(FDCAN_HandleTypeDef *hfdcan, FDCAN_ErrorCountersTypeDef *counters);

#endif /* HYDRA_UMC_HOST_STUB_H7_BRINGUP_BUS_HAL_H */
