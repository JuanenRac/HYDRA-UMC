/* =============================================================================
 * HYDRA-UMC - src/mcu_stm32h757/CM7/Cm7Bringup.c
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * The list of the start-up stages of the CM7; see Cm7Bringup.h and Common/cm7_bringup.h.
 * ========================================================================== */
#include "Cm7Bringup.h"

#if HYDRA_CM7_BRINGUP

#include "RccCm7.h"
#include "SdramFmc.h"

#if HYDRA_RCC_CM7
static int Cm7Bringup_Clock(void *ctx)
{
    (void)ctx;
    return RccCm7_Run();
}
#endif

#if HYDRA_SDRAM_FMC
static int Cm7Bringup_Sdram(void *ctx)
{
    (void)ctx;
    return SdramFmc_Start();
}
#endif

int Cm7Bringup_Start(Cm7BringupReport *report)
{
    Cm7Stage stages[CM7B_STAGE_COUNT];
    stages[CM7B_STAGE_CLOCK].ctx = NULL;
    stages[CM7B_STAGE_CLOCK].required = 1u;
    stages[CM7B_STAGE_CLOCK].needs = 0u;
    stages[CM7B_STAGE_CLOCK].run = NULL;
    stages[CM7B_STAGE_SDRAM].ctx = NULL;
    stages[CM7B_STAGE_SDRAM].required = 0u;
    stages[CM7B_STAGE_SDRAM].needs = 0u;
    stages[CM7B_STAGE_SDRAM].run = NULL;
#if HYDRA_RCC_CM7
    stages[CM7B_STAGE_CLOCK].run = Cm7Bringup_Clock;
    stages[CM7B_STAGE_SDRAM].needs = (uint16_t)(1u << CM7B_STAGE_CLOCK); /* the memory is started on the clock the first stage set up */
#endif
#if HYDRA_SDRAM_FMC
    stages[CM7B_STAGE_SDRAM].run = Cm7Bringup_Sdram;
#endif
    return Cm7Bringup_Run(stages, CM7B_STAGE_COUNT, report);
}

#endif /* HYDRA_CM7_BRINGUP */
