/* =============================================================================
 * HYDRA-UMC Firmware - Host test stand-in for the STM32H7 HAL header (the start-up of the CM7 with the units of its peripherals replaced by doubles)
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * The registers of the clock set-up and of the SDRAM (tests/stubs/h7bringup) and the one handle type that the header of the USB host names. The test of the stages of the peripherals
 * (tests/test_cm7_bringup_stages.c) defines the functions of the units itself, so no register or HAL call of those units is needed here.
 */
#ifndef HYDRA_UMC_HOST_STUB_H7_BRINGUP_ALL_HAL_H
#define HYDRA_UMC_HOST_STUB_H7_BRINGUP_ALL_HAL_H

#include "../h7bringup/stm32h7xx_hal.h"

typedef struct { int handle_id; } HCD_HandleTypeDef;

#endif /* HYDRA_UMC_HOST_STUB_H7_BRINGUP_ALL_HAL_H */
