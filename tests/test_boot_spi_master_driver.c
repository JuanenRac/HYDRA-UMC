/* =============================================================================
 * HYDRA-UMC Firmware - tests/test_boot_spi_master_driver.c
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * Host test of the SPI3 driver of the bootloader as SPI master (src/mcu_stm32h757/CM7/boot/BootSpiMaster.c) against a double of the HAL (tests/stubs/h7bootspi): the double plays the pins
 * and the peripheral and records every call. One source, four cases picked by -DTEST_CASE (the driver keeps its state in statics, so each case is its own program):
 *   1  the starting values (READY not wired): the configuration given to the peripheral, the pins and their idle levels, the chip select low only during a transaction, the answer window of
 *      270 idle bytes, the abort of a transaction that failed, the wait that replaces the line, the watchdog refreshed in every wait;
 *   2  the READY line wired on G10: its clock and its pull-down, the reads, the pause between two reads, the line as the sign that the host has something;
 *   3  the peripheral refuses to start: the driver says so, keeps saying so and never tries again;
 *   4  a set of numbers that cannot work (a divider of 3): nothing is touched.
 * Evidence: simulator.
 *
 *   cc -std=gnu11 -Wall -Wextra -DHYDRA_BOOT_SPI_MASTER=1 -DTEST_CASE=1 -Itests/stubs/h7bootspi -Isrc/mcu_stm32h757/CM7/boot -Isrc/mcu_stm32h757/Common \
 *      -o test_boot_spi_master_driver tests/test_boot_spi_master_driver.c src/mcu_stm32h757/CM7/boot/BootSpiMaster.c
 */
#include <stdio.h>
#include <string.h>

#include "stm32h7xx_hal.h"
#include "BootSpiMaster.h"
#include "spi_boot_master.h"

#ifndef TEST_CASE
#error "build this test with -DTEST_CASE=1, 2, 3 or 4"
#endif
#if !HYDRA_BOOT_SPI_MASTER
#error "this test is for the driver with its switch on: build it with -DHYDRA_BOOT_SPI_MASTER=1"
#endif

static int failures = 0;
#define CHECK(cond, msg) do { if (!(cond)) { printf("  FAIL: %s (line %d)\n", (msg), __LINE__); failures++; } } while (0)

GPIO_TypeDef stub_gpioa = {1}, stub_gpiob = {2};
SPI_TypeDef stub_spi3 = {3};
RCC_TypeDef stub_rcc;
IWDG_HandleTypeDef hiwdg;

/* what the double saw */
static int clock_mask;
static uint32_t spi123_source;
static GPIO_InitTypeDef init_nss, init_clk_miso, init_mosi, init_ready;
static int init_count, ready_inits;
static GPIO_TypeDef *ready_init_port;
static int nss_level = -1;                 /* PA15 now (-1: never driven) */
static int nss_writes;
static int spi_init_calls, spi_init_fail;
static SPI_InitTypeDef spi_seen;
static int transmits, receives, aborts, refreshes, delays;
static uint32_t delay_total;
static uint16_t size_seen;
static uint32_t timeout_seen;
static int nss_during_transfer = -1;
static int tx_all_idle;
static int fail_transfer;
static int ready_level;                    /* what the READY pin reads */
static int ready_reads;
static GPIO_TypeDef *ready_read_port;
static uint16_t ready_read_pin;
static uint8_t last_order[8];

void stub_clock_enable(int which) { clock_mask |= 1 << which; }
void stub_spi123_config(uint32_t source) { spi123_source = source; }

void HAL_GPIO_Init(GPIO_TypeDef *port, GPIO_InitTypeDef *init)
{
    init_count++;
    if (port == GPIOA) init_nss = *init;
    else if (port == GPIOB && init->Mode == GPIO_MODE_AF_PP && init->Pin == (GPIO_PIN_3 | GPIO_PIN_4)) init_clk_miso = *init;
    else if (port == GPIOB && init->Mode == GPIO_MODE_AF_PP) init_mosi = *init;
    else {
        ready_inits++;
        ready_init_port = port;
        init_ready = *init;
    }
}

void HAL_GPIO_WritePin(GPIO_TypeDef *port, uint16_t pin, GPIO_PinState state)
{
    if (port == GPIOA && pin == GPIO_PIN_15) {
        nss_level = (int)state;
        nss_writes++;
    }
}

GPIO_PinState HAL_GPIO_ReadPin(GPIO_TypeDef *port, uint16_t pin)
{
    ready_reads++;
    ready_read_port = port;
    ready_read_pin = pin;
    return ready_level ? GPIO_PIN_SET : GPIO_PIN_RESET;
}

HAL_StatusTypeDef HAL_SPI_Init(SPI_HandleTypeDef *hspi)
{
    spi_init_calls++;
    spi_seen = hspi->Init;
    CHECK(hspi->Instance == SPI3, "the peripheral is SPI3");
    return spi_init_fail ? HAL_ERROR : HAL_OK;
}

HAL_StatusTypeDef HAL_SPI_Transmit(SPI_HandleTypeDef *hspi, uint8_t *tx, uint16_t size, uint32_t timeout)
{
    (void)hspi;
    transmits++;
    size_seen = size;
    timeout_seen = timeout;
    nss_during_transfer = nss_level;
    memcpy(last_order, tx, size < sizeof last_order ? size : (uint16_t)sizeof last_order);
    return fail_transfer ? HAL_TIMEOUT : HAL_OK;
}

HAL_StatusTypeDef HAL_SPI_TransmitReceive(SPI_HandleTypeDef *hspi, uint8_t *tx, uint8_t *rx, uint16_t size, uint32_t timeout)
{
    (void)hspi;
    receives++;
    size_seen = size;
    timeout_seen = timeout;
    nss_during_transfer = nss_level;
    tx_all_idle = 1;
    for (uint16_t i = 0; i < size; i++) {
        if (tx[i] != 0xFFu) tx_all_idle = 0;
        rx[i] = (uint8_t)(i * 3u + 1u);
    }
    return fail_transfer ? HAL_ERROR : HAL_OK;
}

HAL_StatusTypeDef HAL_SPI_Abort(SPI_HandleTypeDef *hspi) { (void)hspi; aborts++; return HAL_OK; }
HAL_StatusTypeDef HAL_IWDG_Refresh(IWDG_HandleTypeDef *h) { (void)h; refreshes++; return HAL_OK; }
void HAL_Delay(uint32_t ms) { delays++; delay_total += ms; }

int main(void)
{
#if TEST_CASE == 1
    uint8_t order[SBM_OVERHEAD];
    uint8_t window[SBM_ANSWER_WINDOW];

    CHECK(BootSpiMaster_HostHasSomething() == 0, "before the start the host is not asked");
    CHECK(BootSpiMaster_Open() == 1, "the starting values open");
    CHECK((clock_mask & 0x0E) == 0x0E, "the clocks of GPIOA, GPIOB and SPI3 are on");
    CHECK(spi123_source == RCC_SPI123CLKSOURCE_CLKP, "the kernel clock of SPI3 is the peripheral clock");
    CHECK(init_nss.Pin == GPIO_PIN_15 && init_nss.Mode == GPIO_MODE_OUTPUT_PP && init_nss.Pull == GPIO_PULLUP, "the chip select is a push-pull output with a pull-up");
    CHECK(nss_level == 1, "the chip select idles high");
    CHECK(init_clk_miso.Pin == (GPIO_PIN_3 | GPIO_PIN_4) && init_clk_miso.Alternate == GPIO_AF6_SPI3, "SCK and MISO: alternate function 6");
    CHECK(init_mosi.Pin == GPIO_PIN_5 && init_mosi.Alternate == GPIO_AF7_SPI3, "MOSI: alternate function 7");
    CHECK(ready_inits == 0 && init_count == 3, "no READY pin is set up while the line is not wired");
    CHECK(spi_init_calls == 1, "the peripheral is started once");
    CHECK(spi_seen.Mode == SPI_MODE_MASTER && spi_seen.Direction == SPI_DIRECTION_2LINES && spi_seen.DataSize == SPI_DATASIZE_8BIT, "master, two lines, eight bits");
    CHECK(spi_seen.CLKPolarity == SPI_POLARITY_LOW && spi_seen.CLKPhase == SPI_PHASE_1EDGE && spi_seen.NSS == SPI_NSS_SOFT && spi_seen.FirstBit == SPI_FIRSTBIT_MSB, "mode 0, software chip select, MSB first");
    CHECK(spi_seen.BaudRatePrescaler == SPI_BAUDRATEPRESCALER_16, "the divider of the file");
    CHECK(spi_seen.TIMode == SPI_TIMODE_DISABLE && spi_seen.CRCCalculation == SPI_CRCCALCULATION_DISABLE, "no TI mode and no hardware CRC");
    CHECK(BootSpiMaster_Open() == 1 && spi_init_calls == 1 && init_count == 3, "a second start touches nothing");
    CHECK(BootSpiMaster_Cfg()->prescaler == 16u && BootSpiMaster_Cfg()->ready_known == 0u, "the numbers in use are those of the file");
    CHECK(BootSpiMaster_HostHasSomething() == 1, "READY not wired: an attempt is made once per start");

    /* the first transaction: the order, with the chip select low only while it is clocked */
    memset(order, 0x5A, sizeof order);
    CHECK(BootSpiMaster_Send(0, order, 10) == 1, "send works");
    CHECK(transmits == 1 && size_seen == 10u && timeout_seen == 20u, "ten bytes with the timeout of the file");
    CHECK(nss_during_transfer == 0 && nss_level == 1, "the chip select is low during the order and high after it");
    CHECK(last_order[0] == 0x5A, "the order is what was given");
    CHECK(refreshes == 1, "the watchdog is refreshed before a transaction");

    /* the second transaction: the answer window, clocked with idle bytes */
    memset(window, 0, sizeof window);
    CHECK(BootSpiMaster_Receive(0, window, SBM_ANSWER_WINDOW) == 1, "receive works");
    CHECK(receives == 1 && size_seen == SBM_ANSWER_WINDOW && tx_all_idle, "270 bytes clocked, every one of them idle");
    CHECK(nss_during_transfer == 0 && nss_level == 1, "the chip select is low during the window and high after it");
    CHECK(window[0] == 1u && window[1] == 4u && window[SBM_ANSWER_WINDOW - 1] == (uint8_t)((SBM_ANSWER_WINDOW - 1u) * 3u + 1u), "the window holds what the peripheral shifted in");
    CHECK(BootSpiMaster_Receive(0, window, SBM_ANSWER_WINDOW + 1u) == 0 && receives == 1, "a window longer than the idle buffer is refused before the peripheral is touched");
    CHECK(BootSpiMaster_Receive(0, window, 10u) == 1 && size_seen == 10u, "a shorter window is clocked as asked");

    /* a transaction that failed is aborted and leaves the chip select high */
    fail_transfer = 1;
    aborts = 0;
    CHECK(BootSpiMaster_Send(0, order, 10) == 0 && aborts == 1 && nss_level == 1, "a failed order: aborted, chip select high");
    CHECK(BootSpiMaster_Receive(0, window, SBM_ANSWER_WINDOW) == 0 && aborts == 2 && nss_level == 1, "a failed window: aborted, chip select high");
    fail_transfer = 0;

    /* READY not wired: the wait replaces the line, and the answer is clocked after it */
    refreshes = 0;
    CHECK(BootSpiMaster_Ready(0) == 1 && delays == 1 && delay_total == 5u, "READY not wired: wait the time of the file and say yes");
    CHECK(BootSpiMaster_Ready(0) == 1 && delays == 2 && delay_total == 10u && refreshes == 2, "every wait refreshes the watchdog");
    CHECK(ready_reads == 0, "no pin is read");
#elif TEST_CASE == 2
    uint8_t window[SBM_ANSWER_WINDOW];

    CHECK(BootSpiMaster_Open() == 1, "the wired line opens");
    CHECK((stub_rcc.AHB4ENR & (1UL << 6)) != 0UL, "the clock of port G is on");
    CHECK(ready_inits == 1 && ready_init_port != 0 && (uintptr_t)ready_init_port == (uintptr_t)(GPIOA_BASE + 6UL * (GPIOB_BASE - GPIOA_BASE)), "the READY pin is set up on port G");
    CHECK(init_ready.Pin == (1u << 10) && init_ready.Mode == GPIO_MODE_INPUT && init_ready.Pull == GPIO_PULLDOWN, "G10, an input with a pull-down (a line nobody drives says nothing)");
    CHECK(BootSpiMaster_Cfg()->ready_known == 1u && BootSpiMaster_Cfg()->ready_port == 6u && BootSpiMaster_Cfg()->ready_pin == 10u, "the numbers in use");

    ready_level = 0;
    CHECK(BootSpiMaster_HostHasSomething() == 0 && ready_read_pin == (1u << 10), "READY low: the host has nothing");
    ready_level = 1;
    CHECK(BootSpiMaster_HostHasSomething() == 1, "READY high: the host has something");

    ready_level = 0;
    CHECK(BootSpiMaster_Ready(0) == 0 && delays == 1 && delay_total == 1u, "READY low: pause the time of the file and say no");
    CHECK(refreshes == 1, "the watchdog is refreshed in the wait");
    ready_level = 1;
    CHECK(BootSpiMaster_Ready(0) == 1 && delays == 1, "READY high: yes, without a pause");
    CHECK(ready_read_port == ready_init_port, "the same port is read");
    CHECK(BootSpiMaster_Receive(0, window, SBM_ANSWER_WINDOW) == 1 && receives == 1, "the window is clocked once READY is high");
#elif TEST_CASE == 3
    spi_init_fail = 1;
    CHECK(BootSpiMaster_Open() == 0, "the peripheral refuses to start");
    CHECK(BootSpiMaster_HostHasSomething() == 0, "a driver that did not start has nothing to say");
    CHECK(BootSpiMaster_Open() == 0 && spi_init_calls == 1, "a refusal is not retried");
#elif TEST_CASE == 4
    CHECK(BootSpiMaster_Open() == 0, "a divider of 3 cannot work");
    CHECK(clock_mask == 0 && init_count == 0 && spi_init_calls == 0, "nothing was touched");
    CHECK(BootSpiMaster_Open() == 0, "and it stays refused");
#else
#error "TEST_CASE is 1, 2, 3 or 4"
#endif

    if (failures == 0) printf("BOOT_SPI_MASTER_DRIVER=PASS case %d\n", TEST_CASE);
    return failures == 0 ? 0 : 1;
}
