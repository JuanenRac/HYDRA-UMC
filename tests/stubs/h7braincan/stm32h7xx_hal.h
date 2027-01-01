/* =============================================================================
 * HYDRA-UMC Firmware - Host test stand-in for the STM32H7 HAL header (the CM4 application's FDCAN1)
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * Just enough of the vendor header for src/mcu_stm32h757/CM4/KinematicBrainCan.c to compile with the host's plain gcc. The functions are declared here and defined by the
 * test, which plays the peripheral: it records the set-up and receives only what the programmed acceptance filters let through.
 */
#ifndef HYDRA_UMC_HOST_STUB_H7_BRAIN_CAN_HAL_H
#define HYDRA_UMC_HOST_STUB_H7_BRAIN_CAN_HAL_H

#include <stddef.h>
#include <stdint.h>

typedef enum { HAL_OK = 0, HAL_ERROR = 1, HAL_BUSY = 2, HAL_TIMEOUT = 3 } HAL_StatusTypeDef;

#define DISABLE 0U
#define ENABLE 1U

typedef struct { int unused; } SPI_HandleTypeDef;
typedef struct { int unused; } IWDG_HandleTypeDef;
typedef struct { volatile uint32_t ECR; } FDCAN_GlobalTypeDef;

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
typedef struct { uint32_t Identifier, IdType, TxFrameType, DataLength, ErrorStateIndicator, BitRateSwitch, FDFormat, TxEventFifoControl, MessageMarker; } FDCAN_TxHeaderTypeDef;
typedef struct { uint32_t Identifier, IdType, RxFrameType, DataLength; } FDCAN_RxHeaderTypeDef;

#define FDCAN1 ((FDCAN_GlobalTypeDef *)&host_fdcan1_registers)
extern FDCAN_GlobalTypeDef host_fdcan1_registers;

#define FDCAN_FRAME_CLASSIC 0U
#define FDCAN_MODE_NORMAL 0U
#define FDCAN_DATA_BYTES_8 4U
#define FDCAN_TX_FIFO_OPERATION 0U
#define FDCAN_STANDARD_ID 0U
#define FDCAN_DATA_FRAME 0U
#define FDCAN_ESI_ACTIVE 0U
#define FDCAN_BRS_OFF 0U
#define FDCAN_CLASSIC_CAN 0U
#define FDCAN_NO_TX_EVENTS 0U
#define FDCAN_RX_FIFO0 0U
#define FDCAN_FILTER_MASK 2U
#define FDCAN_FILTER_TO_RXFIFO0 1U
#define FDCAN_REJECT 1U
#define FDCAN_REJECT_REMOTE 1U

typedef struct { uint32_t Pin, Mode, Pull, Speed, Alternate; } GPIO_InitTypeDef;
typedef struct { int unused; } GPIO_TypeDef;
#define GPIOD ((GPIO_TypeDef *)0)
#define GPIOG ((GPIO_TypeDef *)0)
#define GPIO_PIN_0 0x0001U
#define GPIO_PIN_1 0x0002U
#define GPIO_PIN_7 0x0080U
#define GPIO_PIN_RESET 0
#define GPIO_MODE_AF_PP 2U
#define GPIO_MODE_OUTPUT_PP 1U
#define GPIO_NOPULL 0U
#define GPIO_SPEED_FREQ_LOW 0U
#define GPIO_SPEED_FREQ_HIGH 2U
#define GPIO_AF9_FDCAN1 9U
#define __HAL_RCC_GPIOD_CLK_ENABLE() ((void)0)
#define __HAL_RCC_GPIOG_CLK_ENABLE() ((void)0)
#define __HAL_RCC_FDCAN_CLK_ENABLE() ((void)0)

typedef struct { uint32_t PLL2M, PLL2N, PLL2P, PLL2Q, PLL2R, PLL2RGE, PLL2VCOSEL, PLL2FRACN; } RCC_PLL2InitTypeDef;
typedef struct { uint32_t PeriphClockSelection; RCC_PLL2InitTypeDef PLL2; uint32_t FdcanClockSelection; } RCC_PeriphCLKInitTypeDef;
#define RCC_PERIPHCLK_FDCAN 0x100U
#define RCC_PLL2VCIRANGE_3 3U
#define RCC_PLL2VCOWIDE 0U
#define RCC_FDCANCLKSOURCE_PLL2 2U

void HAL_GPIO_Init(GPIO_TypeDef *port, GPIO_InitTypeDef *init);
void HAL_GPIO_WritePin(GPIO_TypeDef *port, uint32_t pin, int state);
uint32_t HAL_GetTick(void);
void HAL_Delay(uint32_t ms);
void __disable_irq(void);
HAL_StatusTypeDef HAL_RCCEx_PeriphCLKConfig(RCC_PeriphCLKInitTypeDef *clock);
HAL_StatusTypeDef HAL_FDCAN_Init(FDCAN_HandleTypeDef *hfdcan);
HAL_StatusTypeDef HAL_FDCAN_ConfigFilter(FDCAN_HandleTypeDef *hfdcan, FDCAN_FilterTypeDef *filter);
HAL_StatusTypeDef HAL_FDCAN_ConfigGlobalFilter(FDCAN_HandleTypeDef *hfdcan, uint32_t non_matching_std, uint32_t non_matching_ext, uint32_t reject_remote_std, uint32_t reject_remote_ext);
HAL_StatusTypeDef HAL_FDCAN_Start(FDCAN_HandleTypeDef *hfdcan);
HAL_StatusTypeDef HAL_FDCAN_AddMessageToTxFifoQ(FDCAN_HandleTypeDef *hfdcan, FDCAN_TxHeaderTypeDef *header, uint8_t *data);
uint32_t HAL_FDCAN_GetRxFifoFillLevel(FDCAN_HandleTypeDef *hfdcan, uint32_t fifo);
HAL_StatusTypeDef HAL_FDCAN_GetRxMessage(FDCAN_HandleTypeDef *hfdcan, uint32_t fifo, FDCAN_RxHeaderTypeDef *header, uint8_t *data);

#endif /* HYDRA_UMC_HOST_STUB_H7_BRAIN_CAN_HAL_H */
