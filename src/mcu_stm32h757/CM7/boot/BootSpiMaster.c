// =============================================================================
// HYDRA-UMC Kinematic Brain Bootloader (CM7) - BootSpiMaster.c: SPI3 and the READY line for the bootloader as SPI master
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see repo root LICENSE
//
// See BootSpiMaster.h. The pins are those of the profile (docs/platform_profiles.json: host_spi), shared with JTAG, so only SWD can be used on this board. The kernel clock of SPI3 is the 64 MHz oscillator
// of the reset state (the bootloader has no clock tree yet), and the divider comes from config/boot_spi_master.cfg. The watchdog is refreshed in every wait. Not run on a board.
// =============================================================================
#include "BootSpiMaster.h"

#if HYDRA_BOOT_SPI_MASTER

#include "stm32h7xx_hal.h"
#include <string.h>
#include "spi_boot_master.h"

extern IWDG_HandleTypeDef hiwdg; // the watchdog of bootloader_main.c, refreshed in every wait

static SPI_HandleTypeDef g_spi3;
static BootSpiMasterCfg g_cfg;
static uint8_t g_open;         // 0 not tried, 1 open, 2 refused (a refusal is not retried)
static GPIO_TypeDef *g_ready_port;
static uint16_t g_ready_mask;
static uint8_t g_idle[SBM_ANSWER_WINDOW];

// GPIOA..GPIOK sit at the same distance from each other on this chip.
static GPIO_TypeDef *PortOf(uint8_t index) {
    return (GPIO_TypeDef*)(GPIOA_BASE + (uint32_t)index * (GPIOB_BASE - GPIOA_BASE));
}

static uint32_t BaudOf(uint16_t prescaler) {
    switch (prescaler) {
    case 2: return SPI_BAUDRATEPRESCALER_2;
    case 4: return SPI_BAUDRATEPRESCALER_4;
    case 8: return SPI_BAUDRATEPRESCALER_8;
    case 16: return SPI_BAUDRATEPRESCALER_16;
    case 32: return SPI_BAUDRATEPRESCALER_32;
    case 64: return SPI_BAUDRATEPRESCALER_64;
    case 128: return SPI_BAUDRATEPRESCALER_128;
    default: return SPI_BAUDRATEPRESCALER_256;
    }
}

uint8_t BootSpiMaster_Open(void) {
    if (g_open == 1) return 1;
    if (g_open == 2) return 0;
    g_open = 2;
    BootSpiMasterCfg_Defaults(&g_cfg);
    if (!BootSpiMasterCfg_Valid(&g_cfg)) return 0;

    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_GPIOB_CLK_ENABLE();
    __HAL_RCC_SPI3_CLK_ENABLE();
    __HAL_RCC_SPI123_CONFIG(RCC_SPI123CLKSOURCE_CLKP); // the peripheral clock, which is the 64 MHz oscillator until the clock tree is set up

    GPIO_InitTypeDef nss = {0};
    nss.Pin = GPIO_PIN_15;
    nss.Mode = GPIO_MODE_OUTPUT_PP;
    nss.Pull = GPIO_PULLUP;
    nss.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
    HAL_GPIO_Init(GPIOA, &nss);
    HAL_GPIO_WritePin(GPIOA, GPIO_PIN_15, GPIO_PIN_SET);

    GPIO_InitTypeDef clk_and_miso = {0};
    clk_and_miso.Pin = GPIO_PIN_3 | GPIO_PIN_4; // SCK and MISO: alternate function 6
    clk_and_miso.Mode = GPIO_MODE_AF_PP;
    clk_and_miso.Pull = GPIO_NOPULL;
    clk_and_miso.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
    clk_and_miso.Alternate = GPIO_AF6_SPI3;
    HAL_GPIO_Init(GPIOB, &clk_and_miso);

    GPIO_InitTypeDef mosi = {0};
    mosi.Pin = GPIO_PIN_5; // MOSI: alternate function 7
    mosi.Mode = GPIO_MODE_AF_PP;
    mosi.Pull = GPIO_NOPULL;
    mosi.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
    mosi.Alternate = GPIO_AF7_SPI3;
    HAL_GPIO_Init(GPIOB, &mosi);

    if (g_cfg.ready_known) {
        RCC->AHB4ENR |= (1UL << g_cfg.ready_port); // the clock of the port of the READY pin (bit n of AHB4ENR is GPIOn)
        (void)RCC->AHB4ENR;
        g_ready_port = PortOf(g_cfg.ready_port);
        g_ready_mask = (uint16_t)(1U << g_cfg.ready_pin);
        GPIO_InitTypeDef ready = {0};
        ready.Pin = g_ready_mask;
        ready.Mode = GPIO_MODE_INPUT;
        ready.Pull = GPIO_PULLDOWN; // a line that is not driven reads as "nothing to say"
        ready.Speed = GPIO_SPEED_FREQ_LOW;
        HAL_GPIO_Init(g_ready_port, &ready);
    }

    memset(g_idle, 0xFF, sizeof g_idle);
    memset(&g_spi3, 0, sizeof g_spi3);
    g_spi3.Instance = SPI3;
    g_spi3.Init.Mode = SPI_MODE_MASTER;
    g_spi3.Init.Direction = SPI_DIRECTION_2LINES;
    g_spi3.Init.DataSize = SPI_DATASIZE_8BIT;
    g_spi3.Init.CLKPolarity = SPI_POLARITY_LOW;
    g_spi3.Init.CLKPhase = SPI_PHASE_1EDGE;
    g_spi3.Init.NSS = SPI_NSS_SOFT;
    g_spi3.Init.BaudRatePrescaler = BaudOf(g_cfg.prescaler);
    g_spi3.Init.FirstBit = SPI_FIRSTBIT_MSB;
    g_spi3.Init.TIMode = SPI_TIMODE_DISABLE;
    g_spi3.Init.CRCCalculation = SPI_CRCCALCULATION_DISABLE;
    if (HAL_SPI_Init(&g_spi3) != HAL_OK) return 0;
    g_open = 1;
    return 1;
}

const BootSpiMasterCfg *BootSpiMaster_Cfg(void) {
    return &g_cfg;
}

uint8_t BootSpiMaster_HostHasSomething(void) {
    if (g_open != 1) return 0;
    if (!g_cfg.ready_known) return 1;
    return HAL_GPIO_ReadPin(g_ready_port, g_ready_mask) == GPIO_PIN_SET ? 1 : 0;
}

int BootSpiMaster_Send(void *ctx, const uint8_t *tx, uint32_t tx_len) {
    (void)ctx;
    HAL_IWDG_Refresh(&hiwdg);
    HAL_GPIO_WritePin(GPIOA, GPIO_PIN_15, GPIO_PIN_RESET);
    const HAL_StatusTypeDef status = HAL_SPI_Transmit(&g_spi3, (uint8_t*)(uintptr_t)tx, (uint16_t)tx_len, g_cfg.transfer_timeout_ms);
    HAL_GPIO_WritePin(GPIOA, GPIO_PIN_15, GPIO_PIN_SET);
    if (status != HAL_OK) {
        (void)HAL_SPI_Abort(&g_spi3); // a transaction that failed leaves nothing half-clocked for the next one
        return 0;
    }
    return 1;
}

int BootSpiMaster_Receive(void *ctx, uint8_t *rx, uint32_t rx_len) {
    (void)ctx;
    if (rx_len > sizeof g_idle) return 0;
    HAL_IWDG_Refresh(&hiwdg);
    HAL_GPIO_WritePin(GPIOA, GPIO_PIN_15, GPIO_PIN_RESET);
    const HAL_StatusTypeDef status = HAL_SPI_TransmitReceive(&g_spi3, g_idle, rx, (uint16_t)rx_len, g_cfg.transfer_timeout_ms);
    HAL_GPIO_WritePin(GPIOA, GPIO_PIN_15, GPIO_PIN_SET);
    if (status != HAL_OK) {
        (void)HAL_SPI_Abort(&g_spi3);
        return 0;
    }
    return 1;
}

int BootSpiMaster_Ready(void *ctx) {
    (void)ctx;
    HAL_IWDG_Refresh(&hiwdg);
    if (g_cfg.ready_known) {
        if (HAL_GPIO_ReadPin(g_ready_port, g_ready_mask) == GPIO_PIN_SET) return 1;
        HAL_Delay(g_cfg.ready_poll_ms);
        return 0;
    }
    HAL_Delay(g_cfg.answer_wait_ms); // the line is not wired: give the host the time the file says and clock the window; a window with no frame is asked for again
    return 1;
}

#endif // HYDRA_BOOT_SPI_MASTER
