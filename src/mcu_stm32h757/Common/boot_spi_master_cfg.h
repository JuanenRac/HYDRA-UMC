/* =============================================================================
 * HYDRA-UMC Firmware - src/mcu_stm32h757/Common/boot_spi_master_cfg.h
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * boot_spi_master_cfg.h - the numbers of the bootloader as SPI master (HAL-free, host-testable): the starting values of config/boot_spi_master.cfg compiled in, and the checks the
 * driver makes before it touches a pin or a peripheral. A port is its index (0 for A ... 10 for K) and a pin its number (0..15). tools/boot_spi_master_cfg.py reads the file and the test of the
 * repository keeps the two the same (a build can override a value with -D, which the host tests of the driver use to play the other cases). The READY line is not drawn in the schematic: while ready_known is 0 the driver waits answer_wait_ms after an order instead of reading a line.
 * Evidence: simulator.
 * ============================================================================= */
#ifndef HYDRA_UMC_BOOT_SPI_MASTER_CFG_H
#define HYDRA_UMC_BOOT_SPI_MASTER_CFG_H

#include <stdint.h>

#ifndef BSMC_READY_TIMEOUT_POLLS
#define BSMC_READY_TIMEOUT_POLLS 200U
#endif
#ifndef BSMC_READY_POLL_MS
#define BSMC_READY_POLL_MS 1U
#endif
#ifndef BSMC_READY_KNOWN
#define BSMC_READY_KNOWN 0U
#endif
#ifndef BSMC_READY_PORT
#define BSMC_READY_PORT 0U
#endif
#ifndef BSMC_READY_PIN
#define BSMC_READY_PIN 0U
#endif
#ifndef BSMC_ANSWER_WAIT_MS
#define BSMC_ANSWER_WAIT_MS 5U
#endif
#ifndef BSMC_PRESCALER
#define BSMC_PRESCALER 16U
#endif
#ifndef BSMC_TRANSFER_TIMEOUT_MS
#define BSMC_TRANSFER_TIMEOUT_MS 20U
#endif

#define BSMC_PORT_COUNT 11U /* GPIOA to GPIOK */
#define BSMC_POLLS_MAX 100000U
#define BSMC_POLL_MS_MAX 100U
#define BSMC_ANSWER_WAIT_MAX_MS 1000U
#define BSMC_TIMEOUT_MAX_MS 1000U

typedef struct {
    uint32_t ready_timeout_polls;
    uint16_t ready_poll_ms;
    uint8_t ready_known; /* 1: the READY line is wired and ready_port/ready_pin say where */
    uint8_t ready_port;
    uint8_t ready_pin;
    uint16_t answer_wait_ms;
    uint16_t prescaler;
    uint16_t transfer_timeout_ms;
} BootSpiMasterCfg;

static inline void BootSpiMasterCfg_Defaults(BootSpiMasterCfg *c)
{
    c->ready_timeout_polls = BSMC_READY_TIMEOUT_POLLS;
    c->ready_poll_ms = BSMC_READY_POLL_MS;
    c->ready_known = BSMC_READY_KNOWN;
    c->ready_port = BSMC_READY_PORT;
    c->ready_pin = BSMC_READY_PIN;
    c->answer_wait_ms = BSMC_ANSWER_WAIT_MS;
    c->prescaler = BSMC_PRESCALER;
    c->transfer_timeout_ms = BSMC_TRANSFER_TIMEOUT_MS;
}

/* the four pins of SPI3 on the board (SCK PB3, MISO PB4, MOSI PB5, chip select PA15): the READY line cannot be one of them */
static inline int BootSpiMasterCfg_IsSpi3Pin(uint8_t port, uint8_t pin)
{
    if (port == 0U) return pin == 15U;
    return port == 1U && pin >= 3U && pin <= 5U;
}

/* 1 when the set is usable: every number inside its range, the divider a power of two the peripheral has, and, when the line is wired, a real pin that is not one of SPI3 */
static inline int BootSpiMasterCfg_Valid(const BootSpiMasterCfg *c)
{
    if (c == 0) return 0;
    if (c->ready_timeout_polls < 1U || c->ready_timeout_polls > BSMC_POLLS_MAX) return 0;
    if (c->ready_poll_ms > BSMC_POLL_MS_MAX || c->answer_wait_ms > BSMC_ANSWER_WAIT_MAX_MS) return 0;
    if (c->prescaler < 2U || c->prescaler > 256U || (c->prescaler & (c->prescaler - 1U)) != 0U) return 0;
    if (c->transfer_timeout_ms < 1U || c->transfer_timeout_ms > BSMC_TIMEOUT_MAX_MS) return 0;
    if (c->ready_known > 1U) return 0;
    if (c->ready_known != 0U) {
        if (c->ready_port >= BSMC_PORT_COUNT || c->ready_pin > 15U) return 0;
        if (BootSpiMasterCfg_IsSpi3Pin(c->ready_port, c->ready_pin)) return 0;
    }
    return 1;
}

#endif /* HYDRA_UMC_BOOT_SPI_MASTER_CFG_H */
