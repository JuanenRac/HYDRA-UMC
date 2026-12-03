/* =============================================================================
 * HYDRA-UMC Firmware - src/mcu_stm32h757/Common/fmc_pins.h
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * fmc_pins.h - the pins of the FMC towards the SDRAM of the H757 board (HAL-free, host-testable): the starting values of config/sdram_pins.cfg compiled in, the check that they can be used, and
 * the plan the driver follows: which pins of each port are to be given the alternate function of the FMC for a data bus of 16 or 32 bits and for the banks that are fitted. A pin is the
 * number of its port (0 for A ... 10 for K) times 16 plus its number (0..15). The values are those of the alternate-function map of the chip and of the CubeMX project of the board, not
 * yet read from the netlist: they are to be confirmed before the pins are switched on (bench row 43). tools/sdram_pins.py reads the file and the test of the repository keeps the two the same.
 * Evidence: simulator.
 * ============================================================================= */
#ifndef HYDRA_UMC_FMC_PINS_H
#define HYDRA_UMC_FMC_PINS_H

#include <stdint.h>

#define FMCP_PIN(port, pin) ((uint8_t)(((port) << 4) | (pin)))
#define FMCP_ALTERNATE 12U
#define FMCP_PORT_COUNT 11U /* GPIOA to GPIOK */
#define FMCP_ALL_MAX 64U

/* D0 to D31 */
static const uint8_t FMCP_DATA[32] = {FMCP_PIN(3U, 14U), FMCP_PIN(3U, 15U), FMCP_PIN(3U, 0U), FMCP_PIN(3U, 1U), FMCP_PIN(4U, 7U), FMCP_PIN(4U, 8U), FMCP_PIN(4U, 9U), FMCP_PIN(4U, 10U), FMCP_PIN(4U, 11U), FMCP_PIN(4U, 12U), FMCP_PIN(4U, 13U), FMCP_PIN(4U, 14U), FMCP_PIN(4U, 15U), FMCP_PIN(3U, 8U), FMCP_PIN(3U, 9U), FMCP_PIN(3U, 10U), FMCP_PIN(7U, 8U), FMCP_PIN(7U, 9U), FMCP_PIN(7U, 10U), FMCP_PIN(7U, 11U), FMCP_PIN(7U, 12U), FMCP_PIN(7U, 13U), FMCP_PIN(7U, 14U), FMCP_PIN(7U, 15U), FMCP_PIN(8U, 0U), FMCP_PIN(8U, 1U), FMCP_PIN(8U, 2U), FMCP_PIN(8U, 3U), FMCP_PIN(8U, 6U), FMCP_PIN(8U, 7U), FMCP_PIN(8U, 9U), FMCP_PIN(8U, 10U)};
/* A0 to A12 */
static const uint8_t FMCP_ADDRESS[13] = {FMCP_PIN(5U, 0U), FMCP_PIN(5U, 1U), FMCP_PIN(5U, 2U), FMCP_PIN(5U, 3U), FMCP_PIN(5U, 4U), FMCP_PIN(5U, 5U), FMCP_PIN(5U, 12U), FMCP_PIN(5U, 13U), FMCP_PIN(5U, 14U), FMCP_PIN(5U, 15U), FMCP_PIN(6U, 0U), FMCP_PIN(6U, 1U), FMCP_PIN(6U, 2U)};
/* BA0, BA1 */
static const uint8_t FMCP_BANK_ADDRESS[2] = {FMCP_PIN(6U, 4U), FMCP_PIN(6U, 5U)};
/* NBL0 to NBL3 */
static const uint8_t FMCP_BYTE_LANES[4] = {FMCP_PIN(4U, 0U), FMCP_PIN(4U, 1U), FMCP_PIN(8U, 4U), FMCP_PIN(8U, 5U)};
/* SDCLK, SDNCAS, SDNRAS, SDNWE */
static const uint8_t FMCP_CONTROL[4] = {FMCP_PIN(6U, 8U), FMCP_PIN(6U, 15U), FMCP_PIN(5U, 11U), FMCP_PIN(2U, 0U)};
/* bank 1: chip select (SDNE0) and clock enable (SDCKE0) */
static const uint8_t FMCP_BANK1[2] = {FMCP_PIN(2U, 2U), FMCP_PIN(2U, 3U)};
/* bank 2: chip select (SDNE1) and clock enable (SDCKE1) */
static const uint8_t FMCP_BANK2[2] = {FMCP_PIN(7U, 6U), FMCP_PIN(7U, 7U)};

typedef struct {
    uint8_t port;
    uint16_t mask;
} FmcPortMask;

/* 1 when the `count` pins can be used: every port inside the chip and no pin named twice */
static inline int FmcPins_TableValid(const uint8_t *pins, uint32_t count)
{
    if (pins == 0) return 0;
    for (uint32_t i = 0; i < count; i++) {
        if ((pins[i] >> 4) >= FMCP_PORT_COUNT) return 0;
        for (uint32_t j = i + 1U; j < count; j++) {
            if (pins[i] == pins[j]) return 0;
        }
    }
    return 1;
}

static inline void FmcPins_Add(FmcPortMask *by_port, uint8_t pin)
{
    by_port[pin >> 4].mask = (uint16_t)(by_port[pin >> 4].mask | (1U << (pin & 15U)));
}

/* 1 when every pin of the starting values (both banks) can be used together */
static inline int FmcPins_Valid(void)
{
    uint8_t all[FMCP_ALL_MAX];
    uint32_t n = 0;
    for (uint32_t i = 0; i < sizeof FMCP_DATA; i++) all[n++] = FMCP_DATA[i];
    for (uint32_t i = 0; i < sizeof FMCP_ADDRESS; i++) all[n++] = FMCP_ADDRESS[i];
    for (uint32_t i = 0; i < sizeof FMCP_BANK_ADDRESS; i++) all[n++] = FMCP_BANK_ADDRESS[i];
    for (uint32_t i = 0; i < sizeof FMCP_BYTE_LANES; i++) all[n++] = FMCP_BYTE_LANES[i];
    for (uint32_t i = 0; i < sizeof FMCP_CONTROL; i++) all[n++] = FMCP_CONTROL[i];
    for (uint32_t i = 0; i < sizeof FMCP_BANK1; i++) all[n++] = FMCP_BANK1[i];
    for (uint32_t i = 0; i < sizeof FMCP_BANK2; i++) all[n++] = FMCP_BANK2[i];
    return FmcPins_TableValid(all, n);
}

/* The plan: the ports that have pins to set up and the mask of the pins of each, in the order of the ports. `data_bits` is 16 or 32 (the width of the bus of the profile: the byte lanes
 * and the data pins follow it), `bank1` and `bank2` say which chip selects and clock enables are set up. Returns how many ports are in `out` (at most FMCP_PORT_COUNT), 0 for a width that
 * is not 16 or 32. */
static inline uint32_t FmcPins_Plan(uint32_t data_bits, int bank1, int bank2, FmcPortMask out[FMCP_PORT_COUNT])
{
    if (data_bits != 16U && data_bits != 32U) return 0U;
    for (uint32_t i = 0; i < FMCP_PORT_COUNT; i++) {
        out[i].port = (uint8_t)i;
        out[i].mask = 0;
    }
    for (uint32_t i = 0; i < data_bits; i++) FmcPins_Add(out, FMCP_DATA[i]);
    for (uint32_t i = 0; i < sizeof FMCP_ADDRESS; i++) FmcPins_Add(out, FMCP_ADDRESS[i]);
    for (uint32_t i = 0; i < sizeof FMCP_BANK_ADDRESS; i++) FmcPins_Add(out, FMCP_BANK_ADDRESS[i]);
    for (uint32_t i = 0; i < data_bits / 8U; i++) FmcPins_Add(out, FMCP_BYTE_LANES[i]);
    for (uint32_t i = 0; i < sizeof FMCP_CONTROL; i++) FmcPins_Add(out, FMCP_CONTROL[i]);
    if (bank1) {
        for (uint32_t i = 0; i < sizeof FMCP_BANK1; i++) FmcPins_Add(out, FMCP_BANK1[i]);
    }
    if (bank2) {
        for (uint32_t i = 0; i < sizeof FMCP_BANK2; i++) FmcPins_Add(out, FMCP_BANK2[i]);
    }
    uint32_t n = 0;
    for (uint32_t i = 0; i < FMCP_PORT_COUNT; i++) {
        if (out[i].mask != 0U) out[n++] = out[i];
    }
    return n;
}

#endif /* HYDRA_UMC_FMC_PINS_H */
