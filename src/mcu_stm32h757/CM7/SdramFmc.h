/* =============================================================================
 * HYDRA-UMC - src/mcu_stm32h757/CM7/SdramFmc.h
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * The registers behind the start-up of the external SDRAM of the H757 board and the memory test of its windows. Common/sdram_init.h runs the JEDEC sequence (clock enable, a wait
 * of at least 100 us, precharge all, auto-refresh, load of the mode register, refresh rate) through the callbacks of SdramOps, and Common/memtest.h tests a window through the
 * callbacks of MemOps; this unit gives them the real FMC registers and plain volatile accesses to the window of each bank. The pins of the FMC are not set up here (the netlist of
 * the board decides them and they are the one step still missing before a board can run this). OFF by default: with HYDRA_SDRAM_FMC 0 (as it ships) SdramFmc.c compiles to an
 * empty unit and nothing in main of the CM7 calls it. Nothing here has run on a board (bench row 43 runs the start-up and the test on the real memories).
 * ========================================================================== */
#ifndef HYDRA_UMC_SDRAM_FMC_H
#define HYDRA_UMC_SDRAM_FMC_H

#ifndef HYDRA_SDRAM_FMC
#define HYDRA_SDRAM_FMC 0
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

/* Switches the clock of the FMC and the controller on, then runs Sdram_Start on the real registers. Returns 0 (SDRAM_OK) or 1 (SDRAM_ERR_BUSY_TIMEOUT: the controller stayed busy
 * before a command; the memory must not be used then). */
int SdramFmc_Start(void);

/* Runs the data bus, address bus and march tests of Memtest_Run over the first `words` 32-bit words (a power of two) of bank 1 or 2, and returns the status. The test destroys the
 * contents of the window, so it runs before the memory is used. A bank that this build does not enable, a bank that is not 1 or 2, a window that does not fit the size the
 * profile gives the bank and a missing report are refused with MEMTEST_BAD_WINDOW and nothing is written. */
MemtestStatus SdramFmc_Test(unsigned bank, uint32_t words, MemtestReport *report);

#endif /* HYDRA_SDRAM_FMC */

#endif /* HYDRA_UMC_SDRAM_FMC_H */
