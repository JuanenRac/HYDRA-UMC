/* =============================================================================
 * HYDRA-UMC - src/mcu_stm32h757/CM7/Cm7Bringup.h
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * The start-up of the CM7 of the H757 board as one list of stages run by Common/cm7_bringup.h: first the clock (RccCm7, required: the rest runs on the clock it sets), then the
 * external memory (SdramFmc, optional: the board moves without it). A stage whose unit is not built into the image (its own switch is off) is skipped and is not a failure. The
 * buses (FDCAN1, the host link, the F-RAM) join this list when their pins and their transceiver lines are settled; until then they are started by their own units. OFF by default:
 * with HYDRA_CM7_BRINGUP 0 (as it ships) Cm7Bringup.c compiles to an empty unit and nothing in main of the CM7 calls it. Not run on a board; the clock of the real tick of the
 * scheduler (configCPU_CLOCK_HZ) still follows the clock of the reset until the board runs this.
 * ========================================================================== */
#ifndef HYDRA_UMC_CM7_BRINGUP_H
#define HYDRA_UMC_CM7_BRINGUP_H

#ifndef HYDRA_CM7_BRINGUP
#define HYDRA_CM7_BRINGUP 0
#endif

#if HYDRA_CM7_BRINGUP

#include "cm7_bringup.h"

#define CM7B_STAGE_CLOCK 0u
#define CM7B_STAGE_SDRAM 1u
#define CM7B_STAGE_COUNT 2u

/* Runs the stages and fills the report. Returns 0 (nothing fatal), 1 (a required stage failed: the caller keeps the machine in its safe state) or -1 (a bad report pointer). */
int Cm7Bringup_Start(Cm7BringupReport *report);

#endif /* HYDRA_CM7_BRINGUP */

#endif /* HYDRA_UMC_CM7_BRINGUP_H */
