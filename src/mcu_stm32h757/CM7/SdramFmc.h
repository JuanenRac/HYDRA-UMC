/* =============================================================================
 * HYDRA-UMC - src/mcu_stm32h757/CM7/SdramFmc.h
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * The registers behind the start-up of the external SDRAM of the H757 board and the memory test of its windows. Common/sdram_init.h runs the JEDEC sequence (clock enable, a wait
 * of at least 100 us, precharge all, auto-refresh, load of the mode register, refresh rate) through the callbacks of SdramOps, and Common/memtest.h tests a window through the
 * callbacks of MemOps; this unit gives them the real FMC registers and plain volatile accesses to the window of each bank. The pins of the FMC are set up by SdramFmc_SetupPins from the table of
 * Common/fmc_pins.h (config/sdram_pins.cfg) only when HYDRA_SDRAM_FMC_PINS is on, as the first step of SdramFmc_Start; the table is the one of the chip and of the CubeMX project, still to be confirmed
 * against the netlist of the board (bench row 43). OFF by default: with HYDRA_SDRAM_FMC 0 (as it ships) SdramFmc.c compiles to an
 * empty unit and nothing in main of the CM7 calls it. Nothing here has run on a board (bench row 43 runs the start-up and the test on the real memories).
 * ========================================================================== */
#ifndef HYDRA_UMC_SDRAM_FMC_H
#define HYDRA_UMC_SDRAM_FMC_H

#ifndef HYDRA_SDRAM_FMC
#define HYDRA_SDRAM_FMC 0
#endif

#ifndef HYDRA_SDRAM_FMC_PINS
#define HYDRA_SDRAM_FMC_PINS 0
#endif

#if HYDRA_SDRAM_FMC

#include <stdint.h>

#include "stm32h7xx_hal.h"
#include "sdram_init.h"
#include "memtest.h"

#if !defined(HYDRA_PLATFORM_H757)
#error "the SDRAM driver of the CM7 is for the H757 platform: build with -DHYDRA_PLATFORM_H757"
#endif

#ifndef SDRAMFMC_BANK1_BASE
#define SDRAMFMC_BANK1_BASE ((volatile uint32_t *)HYDRA_MEM_SDRAM_BANK1_ORIGIN)
#endif
#ifndef SDRAMFMC_BANK2_BASE
#define SDRAMFMC_BANK2_BASE ((volatile uint32_t *)HYDRA_MEM_SDRAM_BANK2_ORIGIN)
#endif

/* What SdramFmc_Start returns when the pins could not be set up (only with HYDRA_SDRAM_FMC_PINS): the table of the pins is refused and no pin was touched. */
#define SDRAMFMC_E_PINS 2

#if HYDRA_SDRAM_FMC_PINS
/* Gives the alternate function of the FMC to the pins of the plan of Common/fmc_pins.h for the width of the bus and the banks of the profile (the clock of each port first, every pin very fast,
 * no pull). 1 when the pins were set up; 0 when the table is refused (a pin named twice, a port outside the chip, a width that is not 16 or 32) and nothing was touched. */
int SdramFmc_SetupPins(void);
#endif

/* Sets up the pins first when HYDRA_SDRAM_FMC_PINS is on (and returns SDRAMFMC_E_PINS when it cannot), switches the clock of the FMC and the controller on, then runs Sdram_Start on the real
 * registers. Returns 0 (SDRAM_OK), 1 (SDRAM_ERR_BUSY_TIMEOUT: the controller stayed busy before a command; the memory must not be used then) or SDRAMFMC_E_PINS. */
int SdramFmc_Start(void);

/* Runs the data bus, address bus and march tests of Memtest_Run over the first `words` 32-bit words (a power of two) of bank 1 or 2, and returns the status. The test destroys the
 * contents of the window, so it runs before the memory is used. A bank that this build does not enable, a bank that is not 1 or 2, a window that does not fit the size the
 * profile gives the bank and a missing report are refused with MEMTEST_BAD_WINDOW and nothing is written. */
MemtestStatus SdramFmc_Test(unsigned bank, uint32_t words, MemtestReport *report);

#endif /* HYDRA_SDRAM_FMC */

#endif /* HYDRA_UMC_SDRAM_FMC_H */
