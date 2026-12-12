/* =============================================================================
 * HYDRA-UMC Firmware - Host test stand-in for the STM32H7 HAL header (the gateway of the CM7: SPI3 and FDCAN1)
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * The FDCAN calls of tests/stubs/h7fdcan plus just enough of the HAL of the pins and of SPI3 for the host link driver (src/mcu_stm32h757/CM7/HostLinkSpi3.c) to compile with the
 * host's plain gcc. The functions are declared here and defined by the test, which plays the peripherals and records what the drivers did.
 */
#ifndef HYDRA_UMC_HOST_STUB_H7_GATEWAY_HAL_H
#define HYDRA_UMC_HOST_STUB_H7_GATEWAY_HAL_H

#include "../h7fdcan/stm32h7xx_hal.h"

typedef struct { int port_id; } GPIO_TypeDef;
typedef struct { int instance_id; } SPI_TypeDef;
typedef struct { uint32_t Pin, Mode, Pull, Speed, Alternate; } GPIO_InitTypeDef;
typedef struct {
    uint32_t Mode, Direction, DataSize, CLKPolarity, CLKPhase, NSS, BaudRatePrescaler, FirstBit, TIMode, CRCCalculation;
} SPI_InitTypeDef;
typedef struct {
    SPI_TypeDef *Instance;
    SPI_InitTypeDef Init;
} SPI_HandleTypeDef;
typedef enum { GPIO_PIN_RESET = 0, GPIO_PIN_SET = 1 } GPIO_PinState;

extern GPIO_TypeDef stub_gpioa;
extern GPIO_TypeDef stub_gpiob;
extern SPI_TypeDef stub_spi3;
#define GPIOA (&stub_gpioa)
#define GPIOB (&stub_gpiob)
#define SPI3 (&stub_spi3)

#define GPIO_PIN_3 (1u << 3)
#define GPIO_PIN_4 (1u << 4)
#define GPIO_PIN_5 (1u << 5)
#define GPIO_PIN_15 (1u << 15)
#define GPIO_MODE_OUTPUT_PP 1u
#define GPIO_MODE_AF_PP 2u
#define GPIO_NOPULL 0u
#define GPIO_PULLUP 1u
#define GPIO_SPEED_FREQ_VERY_HIGH 3u
#define GPIO_AF6_SPI3 6u
#define GPIO_AF7_SPI3 7u

#define SPI_MODE_MASTER 0x04000000U
#define SPI_DIRECTION_2LINES 0U
#define SPI_DATASIZE_8BIT 7U
#define SPI_POLARITY_LOW 0U
#define SPI_PHASE_1EDGE 0U
#define SPI_NSS_SOFT 0x02000000U
#define SPI_FIRSTBIT_MSB 0U
#define SPI_TIMODE_DISABLE 0U
#define SPI_CRCCALCULATION_DISABLE 0U
#define SPI_BAUDRATEPRESCALER_2 0x00000000U
#define SPI_BAUDRATEPRESCALER_4 0x10000000U
#define SPI_BAUDRATEPRESCALER_8 0x20000000U
#define SPI_BAUDRATEPRESCALER_16 0x30000000U
#define SPI_BAUDRATEPRESCALER_32 0x40000000U
#define SPI_BAUDRATEPRESCALER_64 0x50000000U
#define SPI_BAUDRATEPRESCALER_128 0x60000000U
#define SPI_BAUDRATEPRESCALER_256 0x70000000U

/* which clock was switched on: the test counts them */
#define STUB_CLOCK_GPIOA 0
#define STUB_CLOCK_GPIOB 1
#define STUB_CLOCK_SPI3 2
void stub_clock_enable(int which);
#define __HAL_RCC_GPIOA_CLK_ENABLE() stub_clock_enable(STUB_CLOCK_GPIOA)
#define __HAL_RCC_GPIOB_CLK_ENABLE() stub_clock_enable(STUB_CLOCK_GPIOB)
#define __HAL_RCC_SPI3_CLK_ENABLE() stub_clock_enable(STUB_CLOCK_SPI3)

void HAL_GPIO_Init(GPIO_TypeDef *port, GPIO_InitTypeDef *init);
void HAL_GPIO_WritePin(GPIO_TypeDef *port, uint16_t pin, GPIO_PinState state);
HAL_StatusTypeDef HAL_SPI_Init(SPI_HandleTypeDef *hspi);
HAL_StatusTypeDef HAL_SPI_TransmitReceive(SPI_HandleTypeDef *hspi, uint8_t *tx, uint8_t *rx, uint16_t size, uint32_t timeout);
HAL_StatusTypeDef HAL_SPI_Abort(SPI_HandleTypeDef *hspi);

#endif /* HYDRA_UMC_HOST_STUB_H7_GATEWAY_HAL_H */
