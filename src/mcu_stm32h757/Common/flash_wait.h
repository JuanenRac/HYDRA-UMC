/* =============================================================================
 * HYDRA-UMC Firmware - src/mcu_stm32h757/Common/flash_wait.h
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * flash_wait.h - the wait states the flash needs for a bus clock (HAL-free, host-testable), one table for both cores. The bus limits of voltage scale 1 are the ones the CM7 uses
 * (200 MHz); above 210 MHz at scale 0 four wait states are taken, as the start-up examples of the chip maker do for a 240 MHz bus: one more than needed is safe, one less is not.
 * tests/test_flash_wait.c. Evidence: simulator; the numbers of the reference manual of the chip are still to be compared and nothing here has run on a board.
 * ============================================================================= */
#ifndef HYDRA_UMC_FLASH_WAIT_H
#define HYDRA_UMC_FLASH_WAIT_H

#include <stdint.h>

static inline uint32_t FlashWait_States(uint32_t hclk_hz, uint8_t scale0)
{
    if (hclk_hz <= 70000000UL) return 0UL;
    if (hclk_hz <= 140000000UL) return 1UL;
    if (hclk_hz <= 210000000UL) return 2UL;
    return scale0 ? 4UL : 3UL;
}

#endif /* HYDRA_UMC_FLASH_WAIT_H */
