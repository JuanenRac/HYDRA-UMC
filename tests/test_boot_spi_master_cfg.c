/* =============================================================================
 * HYDRA-UMC Firmware - tests/test_boot_spi_master_cfg.c
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * Host test of the numbers of the bootloader as SPI master (src/mcu_stm32h757/Common/boot_spi_master_cfg.h): the starting values are valid and say the READY line is not wired, and every way
 * a set can be wrong is refused (a count or a time out of range, a divider the peripheral does not have, a READY pin outside the chip or one of the four pins of SPI3). Evidence: simulator.
 *
 *   cc -std=c11 -Wall -Wextra -Werror -Isrc/mcu_stm32h757/Common -o test_boot_spi_master_cfg tests/test_boot_spi_master_cfg.c
 */
#include <stdio.h>

#include "boot_spi_master_cfg.h"

static int failures = 0;
#define CHECK(cond, msg) do { if (!(cond)) { printf("  FAIL: %s (line %d)\n", (msg), __LINE__); failures++; } } while (0)

int main(void)
{
    BootSpiMasterCfg c, d;

    BootSpiMasterCfg_Defaults(&c);
    CHECK(c.ready_timeout_polls == BSMC_READY_TIMEOUT_POLLS && c.ready_poll_ms == BSMC_READY_POLL_MS && c.answer_wait_ms == BSMC_ANSWER_WAIT_MS, "defaults: the waits");
    CHECK(c.prescaler == BSMC_PRESCALER && c.transfer_timeout_ms == BSMC_TRANSFER_TIMEOUT_MS, "defaults: the peripheral");
    CHECK(c.ready_known == 0U && c.ready_port == BSMC_READY_PORT && c.ready_pin == BSMC_READY_PIN, "defaults: the READY line is not wired");
    CHECK(BootSpiMasterCfg_Valid(&c), "the starting values are valid");
    CHECK(!BootSpiMasterCfg_Valid(0), "null");

    d = c;
    d.ready_timeout_polls = 0;
    CHECK(!BootSpiMasterCfg_Valid(&d), "no polls at all");
    d.ready_timeout_polls = BSMC_POLLS_MAX + 1U;
    CHECK(!BootSpiMasterCfg_Valid(&d), "too many polls");
    d.ready_timeout_polls = BSMC_POLLS_MAX;
    CHECK(BootSpiMasterCfg_Valid(&d), "the most polls");
    d = c;
    d.ready_poll_ms = BSMC_POLL_MS_MAX + 1U;
    CHECK(!BootSpiMasterCfg_Valid(&d), "a pause between polls that is too long");
    d.ready_poll_ms = 0;
    CHECK(BootSpiMasterCfg_Valid(&d), "no pause between polls");
    d = c;
    d.answer_wait_ms = BSMC_ANSWER_WAIT_MAX_MS + 1U;
    CHECK(!BootSpiMasterCfg_Valid(&d), "a wait for the answer that is too long");
    d.answer_wait_ms = 0;
    CHECK(BootSpiMasterCfg_Valid(&d), "no wait for the answer");

    d = c;
    d.prescaler = 1;
    CHECK(!BootSpiMasterCfg_Valid(&d), "a divider below 2");
    d.prescaler = 3;
    CHECK(!BootSpiMasterCfg_Valid(&d), "a divider that is not a power of two");
    d.prescaler = 512;
    CHECK(!BootSpiMasterCfg_Valid(&d), "a divider above 256");
    d.prescaler = 2;
    CHECK(BootSpiMasterCfg_Valid(&d), "the smallest divider");
    d.prescaler = 256;
    CHECK(BootSpiMasterCfg_Valid(&d), "the largest divider");
    d = c;
    d.transfer_timeout_ms = 0;
    CHECK(!BootSpiMasterCfg_Valid(&d), "no timeout");
    d.transfer_timeout_ms = BSMC_TIMEOUT_MAX_MS + 1U;
    CHECK(!BootSpiMasterCfg_Valid(&d), "a timeout that is too long");

    d = c;
    d.ready_known = 2;
    CHECK(!BootSpiMasterCfg_Valid(&d), "the flag of the READY line is 0 or 1");
    d = c;
    d.ready_known = 1;
    d.ready_port = 6; /* G */
    d.ready_pin = 10;
    CHECK(BootSpiMasterCfg_Valid(&d), "a wired READY line on G10");
    d.ready_port = BSMC_PORT_COUNT;
    CHECK(!BootSpiMasterCfg_Valid(&d), "a READY port outside the chip");
    d.ready_port = 6;
    d.ready_pin = 16;
    CHECK(!BootSpiMasterCfg_Valid(&d), "a READY pin above 15");
    d.ready_port = 0; /* PA15 is the chip select of SPI3 */
    d.ready_pin = 15;
    CHECK(!BootSpiMasterCfg_Valid(&d), "READY on the chip select of SPI3");
    d.ready_pin = 14;
    CHECK(BootSpiMasterCfg_Valid(&d), "PA14 is not a pin of SPI3");
    d.ready_port = 1; /* PB3 SCK, PB4 MISO, PB5 MOSI */
    d.ready_pin = 3;
    CHECK(!BootSpiMasterCfg_Valid(&d), "READY on SCK");
    d.ready_pin = 4;
    CHECK(!BootSpiMasterCfg_Valid(&d), "READY on MISO");
    d.ready_pin = 5;
    CHECK(!BootSpiMasterCfg_Valid(&d), "READY on MOSI");
    d.ready_pin = 2;
    CHECK(BootSpiMasterCfg_Valid(&d), "PB2 is not a pin of SPI3");
    d.ready_pin = 6;
    CHECK(BootSpiMasterCfg_Valid(&d), "PB6 is not a pin of SPI3");
    d.ready_port = 2;
    d.ready_pin = 4;
    CHECK(BootSpiMasterCfg_Valid(&d), "PC4 is not a pin of SPI3");
    d = c;
    d.ready_known = 0;
    d.ready_port = BSMC_PORT_COUNT; /* not read while the line is not wired */
    CHECK(BootSpiMasterCfg_Valid(&d), "a pin that is not read is not checked");

    if (failures == 0) printf("BOOT_SPI_MASTER_CFG=PASS\n");
    return failures == 0 ? 0 : 1;
}
