/* =============================================================================
 * HYDRA-UMC Firmware - Host test stand-in for the STM32H7 HAL header (GPIO, SPI3 and the tick, for the bootloader as SPI master)
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * Just enough of the vendor header for the SPI3 driver of the bootloader as SPI master (src/mcu_stm32h757/CM7/boot/BootSpiMaster.c) to compile with the host's plain gcc. The functions
 * are declared here and defined by the test, which plays the pins and the SPI peripheral and records what the driver did.
 */
#ifndef HYDRA_UMC_HOST_STUB_H7_BOOTSPI_HAL_H
#define HYDRA_UMC_HOST_STUB_H7_BOOTSPI_HAL_H

#include <stddef.h>
#include <stdint.h>

typedef enum { HAL_OK = 0, HAL_ERROR = 1, HAL_BUSY = 2, HAL_TIMEOUT = 3 } HAL_StatusTypeDef;
typedef enum { GPIO_PIN_RESET = 0, GPIO_PIN_SET = 1 } GPIO_PinState;

typedef struct { int port_id; } GPIO_TypeDef;
typedef struct { int instance_id; } SPI_TypeDef;
typedef struct { volatile uint32_t AHB4ENR; } RCC_TypeDef;
typedef struct { int unused; } IWDG_HandleTypeDef;

typedef struct {
    uint32_t Pin, Mode, Pull, Speed, Alternate;
} GPIO_InitTypeDef;

typedef struct {
    uint32_t Mode, Direction, DataSize, CLKPolarity, CLKPhase, NSS, BaudRatePrescaler, FirstBit, TIMode, CRCCalculation;
} SPI_InitTypeDef;

typedef struct {
    SPI_TypeDef *Instance;
    SPI_InitTypeDef Init;
} SPI_HandleTypeDef;

extern GPIO_TypeDef stub_gpioa, stub_gpiob;
extern SPI_TypeDef stub_spi3;
extern RCC_TypeDef stub_rcc;
#define GPIOA (&stub_gpioa)
#define GPIOB (&stub_gpiob)
#define SPI3 (&stub_spi3)
#define RCC (&stub_rcc)
#define GPIOA_BASE 0x58020000UL /* only the distance between two ports is used */
#define GPIOB_BASE 0x58020400UL

#define GPIO_PIN_3 (1u << 3)
#define GPIO_PIN_4 (1u << 4)
#define GPIO_PIN_5 (1u << 5)
#define GPIO_PIN_15 (1u << 15)
#define GPIO_MODE_INPUT 0u
#define GPIO_MODE_OUTPUT_PP 1u
#define GPIO_MODE_AF_PP 2u
#define GPIO_NOPULL 0u
#define GPIO_PULLUP 1u
#define GPIO_PULLDOWN 2u
#define GPIO_SPEED_FREQ_LOW 0u
#define GPIO_SPEED_FREQ_VERY_HIGH 3u
#define GPIO_AF6_SPI3 6u
#define GPIO_AF7_SPI3 7u

#define SPI_MODE_MASTER 1u
#define SPI_DIRECTION_2LINES 0u
#define SPI_DATASIZE_8BIT 7u
#define SPI_POLARITY_LOW 0u
#define SPI_PHASE_1EDGE 0u
#define SPI_NSS_SOFT 1u
#define SPI_BAUDRATEPRESCALER_2 0x00000000u
#define SPI_BAUDRATEPRESCALER_4 0x10000000u
#define SPI_BAUDRATEPRESCALER_8 0x20000000u
#define SPI_BAUDRATEPRESCALER_16 0x30000000u
#define SPI_BAUDRATEPRESCALER_32 0x40000000u
#define SPI_BAUDRATEPRESCALER_64 0x50000000u
#define SPI_BAUDRATEPRESCALER_128 0x60000000u
#define SPI_BAUDRATEPRESCALER_256 0x70000000u
#define SPI_FIRSTBIT_MSB 0u
#define SPI_TIMODE_DISABLE 0u
#define SPI_CRCCALCULATION_DISABLE 0u

#define RCC_SPI123CLKSOURCE_CLKP 0x00000004u
void stub_clock_enable(int which);
void stub_spi123_config(uint32_t source);
#define __HAL_RCC_GPIOA_CLK_ENABLE() stub_clock_enable(1)
#define __HAL_RCC_GPIOB_CLK_ENABLE() stub_clock_enable(2)
#define __HAL_RCC_SPI3_CLK_ENABLE() stub_clock_enable(3)
#define __HAL_RCC_SPI123_CONFIG(source) stub_spi123_config(source)

void HAL_GPIO_Init(GPIO_TypeDef *port, GPIO_InitTypeDef *init);
void HAL_GPIO_WritePin(GPIO_TypeDef *port, uint16_t pin, GPIO_PinState state);
GPIO_PinState HAL_GPIO_ReadPin(GPIO_TypeDef *port, uint16_t pin);
HAL_StatusTypeDef HAL_SPI_Init(SPI_HandleTypeDef *hspi);
HAL_StatusTypeDef HAL_SPI_Transmit(SPI_HandleTypeDef *hspi, uint8_t *tx, uint16_t size, uint32_t timeout);
HAL_StatusTypeDef HAL_SPI_TransmitReceive(SPI_HandleTypeDef *hspi, uint8_t *tx, uint8_t *rx, uint16_t size, uint32_t timeout);
HAL_StatusTypeDef HAL_SPI_Abort(SPI_HandleTypeDef *hspi);
HAL_StatusTypeDef HAL_IWDG_Refresh(IWDG_HandleTypeDef *hiwdg);
void HAL_Delay(uint32_t ms);

#endif /* HYDRA_UMC_HOST_STUB_H7_BOOTSPI_HAL_H */
