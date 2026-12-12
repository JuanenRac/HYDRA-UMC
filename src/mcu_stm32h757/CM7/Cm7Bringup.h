/* =============================================================================
 * HYDRA-UMC - src/mcu_stm32h757/CM7/Cm7Bringup.h
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * The start-up of the CM7 of the H757 board as one list of stages run by Common/cm7_bringup.h: first the clock (RccCm7, required: the rest runs on the clock it sets), then the
 * external memory (SdramFmc, optional: the board moves without it), then the two buses the CM7 owns on this board: FDCAN1 (the stack bus, Fdcan1Start, pins PB8 and PB9) and I2C4
 * (the F-RAM, FramI2c4, pins PD12 and PD13). Both buses are optional stages: a bus that does not come up is recorded in the report and the caller decides what to do (nothing moves
 * on a brain with no stack bus). The host link and the other buses join the list when their pins and their transceiver lines are settled; until then they are started by their own
 * units. A stage whose unit is not built into the image (its own switch is off) is skipped and is not a failure. OFF by default:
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

#ifndef HYDRA_FDCAN1_START
#define HYDRA_FDCAN1_START 0
#endif
#ifndef HYDRA_FRAM_I2C4_CM7
#define HYDRA_FRAM_I2C4_CM7 0
#endif

#define CM7B_STAGE_CLOCK 0u
#define CM7B_STAGE_SDRAM 1u
#define CM7B_STAGE_STACK_BUS 2u /* FDCAN1: HYDRA_FDCAN1_START */
#define CM7B_STAGE_FRAM 3u      /* I2C4 of the F-RAM: HYDRA_FRAM_I2C4_CM7 */
#define CM7B_STAGE_COUNT 4u

/* What a stage that failed returns (the report keeps the first one): the family in the high byte, the detail below it. */
#define CM7B_ERR_STACK_PLAN 0x100  /* | the FDCP_E_* of the plan of the bit timing */
#define CM7B_ERR_STACK_START 0x200 /* | the FDS_FAULT_* bits of Fdcan1Start_Run */
#define CM7B_ERR_FRAM_PLAN 0x400   /* | the I2CP_E_* of the timing word of I2C4 */
#define CM7B_ERR_FRAM_OPEN 0x500   /* FramI2c4_Open refused the peripheral */

/* Runs the stages and fills the report. Returns 0 (nothing fatal), 1 (a required stage failed: the caller keeps the machine in its safe state) or -1 (a bad report pointer). */
int Cm7Bringup_Start(Cm7BringupReport *report);

#if HYDRA_FDCAN1_START
#include "Fdcan1Start.h"
/* The handle of FDCAN1 as the stack-bus stage left it (started when that stage worked): what the gateway and the error counters (Fdcan1Start_ErrorCounters) are bound to. */
FDCAN_HandleTypeDef *Cm7Bringup_StackBus(void);
#endif

#if HYDRA_FRAM_I2C4_CM7
#include "FramI2c4.h"
/* The bus of the F-RAM as the F-RAM stage left it (usable when that stage worked): what FramI2c_Init takes. */
const FramI2cBus_t *Cm7Bringup_FramBus(void);
#endif

#endif /* HYDRA_CM7_BRINGUP */

#endif /* HYDRA_UMC_CM7_BRINGUP_H */
