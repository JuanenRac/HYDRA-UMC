/* =============================================================================
 * HYDRA-UMC - src/mcu_stm32h757/CM7/Cm7Bringup.h
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * The start-up of the CM7 of the H757 board as one list of stages run by Common/cm7_bringup.h: first the clock (RccCm7, required: the rest runs on the clock it sets), then the
 * external memory (SdramFmc, optional: the board moves without it), then the two buses the CM7 owns on this board: FDCAN1 (the stack bus, Fdcan1Start, pins PB8 and PB9) and I2C4
 * (the F-RAM, FramI2c4, pins PD12 and PD13). Both buses are optional stages: a bus that does not come up is recorded in the report and the caller decides what to do (nothing moves
 * on a brain with no stack bus). After the two buses come the peripherals that exist as units: ADC1 to ADC3, the DAC (both outputs at 0 V and asked for nothing else), I2C1 to I2C3,
 * SPI6 towards the TMC5160 cards, the USB host, the DSI host, the hash unit and the cycle counter of the PIN bench; each is optional and is built only when the switch of its own unit
 * is on. The host link (SPI3) is started by the gateway unit. A stage whose unit is not built into the image (its own switch is off) is skipped and is not a failure. OFF by default:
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
#ifndef HYDRA_FDCAN2_START
#define HYDRA_FDCAN2_START 0
#endif
/* The units of the new stages: the header of each one gives its switch the value 0 when nobody defined it. */
#include "AdcReader.h"
#include "DacOut.h"
#include "I2cBuses.h"
#include "TmcCardSpi6.h"
#include "UsbHostFs.h"
#include "DsiHost.h"
#include "HashCm7.h"
#include "PinBenchCm7.h"

#define CM7B_STAGE_CLOCK 0u
#define CM7B_STAGE_SDRAM 1u
#define CM7B_STAGE_STACK_BUS 2u /* FDCAN1: HYDRA_FDCAN1_START */
#define CM7B_STAGE_FRAM 3u      /* I2C4 of the F-RAM: HYDRA_FRAM_I2C4_CM7 */
/* The stages of the peripherals that exist as units but that nothing started. Each one is built only when the switch of its own unit is on (all are 0 as they ship), needs the clock
 * stage when that one is built, and is optional: a peripheral that does not come up is recorded and the others go on. The order is the one of the list: the converters (the DAC
 * is left at 0 V), the general I2C buses, the card SPI, the USB host, the display link, then the hash unit and the cycle counter of the PIN check. */
#define CM7B_STAGE_ADC 4u       /* ADC1 to ADC3: HYDRA_ADC_CM7 */
#define CM7B_STAGE_DAC 5u       /* DAC1, both outputs at 0 V: HYDRA_DAC_CM7 */
#define CM7B_STAGE_I2C_BUSES 6u /* I2C1 to I2C3: HYDRA_I2C_BUSES_CM7 */
#define CM7B_STAGE_SPI6 7u      /* SPI6 towards the TMC5160 cards: HYDRA_TMC_CARD_SPI6 */
#define CM7B_STAGE_USB_HOST 8u  /* the front USB port as a host: HYDRA_USB_HOST_CM7 */
#define CM7B_STAGE_DSI 9u       /* the DSI host of the panel: HYDRA_DSI_HOST */
#define CM7B_STAGE_HASH 10u     /* the hash peripheral of the PIN check: HYDRA_PIN_HASH_CM7 */
#define CM7B_STAGE_PIN_BENCH 11u /* the cycle counter of the PIN cost bench: HYDRA_PIN_BENCH_CM7 */
/* The bus of the tool head: FDCAN2 on PB12 and PB13 behind the isolated transceiver, started with the plan placed after the one of FDCAN1 in the shared message RAM
 * (Common/fdcan_plan.h, FdcanPlan_MakeField; the filter is the one of config/fdcan2.cfg). Built only with HYDRA_FDCAN2_START (which needs HYDRA_FDCAN1_START: the same start-up code
 * runs both controllers), optional, after the clock stage. It is last in the list so that the numbers of the stages above do not move. */
#define CM7B_STAGE_FIELD_BUS 12u /* FDCAN2: HYDRA_FDCAN2_START */
#define CM7B_STAGE_COUNT 13u

/* What a stage that failed returns (the report keeps the first one): the family in the high byte, the detail below it. */
#define CM7B_ERR_STACK_PLAN 0x100  /* | the FDCP_E_* of the plan of the bit timing */
#define CM7B_ERR_STACK_START 0x200 /* | the FDS_FAULT_* bits of Fdcan1Start_Run */
#define CM7B_ERR_FRAM_PLAN 0x400   /* | the I2CP_E_* of the timing word of I2C4 */
#define CM7B_ERR_FRAM_OPEN 0x500   /* FramI2c4_Open refused the peripheral */
#define CM7B_ERR_ADC 0x600         /* | (adc number 1 to 3) << 4 | the ADCR_E_* of AdcReader_Open */
#define CM7B_ERR_DAC 0x700         /* | the DACO_E_* of DacOut_Open or of the first set to 0 V */
#define CM7B_ERR_I2C_PLAN 0x800    /* | (bus 0 to 2) << 4 | the I2CP_E_* of the timing word */
#define CM7B_ERR_I2C_OPEN 0x900    /* | the bus 0 to 2 that I2cBuses_Open refused */
#define CM7B_ERR_SPI6 0xA00        /* TmcCardSpi6_Init refused the settings or the peripheral */
#define CM7B_ERR_USB 0xB00         /* | the USBH_E_* of UsbHostFs_Open */
#define CM7B_ERR_DSI_PLAN 0xC00    /* | the DSIP_E_* of the plan of the link */
#define CM7B_ERR_DSI_OPEN 0xD00    /* | the DSIH_E_* of DsiHost_Open */
#define CM7B_ERR_HASH 0xE00        /* HashCm7_Init refused its settings */
#define CM7B_ERR_FIELD_PLAN 0xF00  /* | the FDCP_E_* of the plan of the field bus (its timing, its filter or its place in the message RAM) */
#define CM7B_ERR_FIELD_START 0x1000 /* | the FDS_FAULT_* bits of Fdcan1Start_Run for FDCAN2 */

/* Runs the stages and fills the report. Returns 0 (nothing fatal), 1 (a required stage failed: the caller keeps the machine in its safe state) or -1 (a bad report pointer). */
int Cm7Bringup_Start(Cm7BringupReport *report);

#if HYDRA_FDCAN1_START
#include "Fdcan1Start.h"
/* The handle of FDCAN1 as the stack-bus stage left it (started when that stage worked): what the gateway and the error counters (Fdcan1Start_ErrorCounters) are bound to. */
FDCAN_HandleTypeDef *Cm7Bringup_StackBus(void);
#endif

#if HYDRA_FDCAN2_START
/* The handle of FDCAN2 as the field-bus stage left it (started when that stage worked): what the field tier of the gateway (GatewayFdcan2) is bound to. */
FDCAN_HandleTypeDef *Cm7Bringup_FieldBus(void);
#endif

#if HYDRA_FRAM_I2C4_CM7
#include "FramI2c4.h"
/* The bus of the F-RAM as the F-RAM stage left it (usable when that stage worked): what FramI2c_Init takes. */
const FramI2cBus_t *Cm7Bringup_FramBus(void);
#endif

#endif /* HYDRA_CM7_BRINGUP */

#endif /* HYDRA_UMC_CM7_BRINGUP_H */
