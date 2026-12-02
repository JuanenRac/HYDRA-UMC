/* =============================================================================
 * HYDRA-UMC Firmware - Host test stand-in for the STM32H7 device header (the registers of the clock set-up and of the SDRAM together)
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * The two stand-ins that the units of the start-up of the CM7 use one by one (tests/stubs/h7rcc and tests/stubs/h7fmc), in one header, for the test of the list of stages
 * (src/mcu_stm32h757/CM7/Cm7Bringup.c) that builds both units into one program.
 */
#ifndef HYDRA_UMC_HOST_STUB_H7_BRINGUP_HAL_H
#define HYDRA_UMC_HOST_STUB_H7_BRINGUP_HAL_H

#include "../h7rcc/stm32h7xx_hal.h"
#include "../h7fmc/stm32h7xx_hal.h"

#endif /* HYDRA_UMC_HOST_STUB_H7_BRINGUP_HAL_H */
