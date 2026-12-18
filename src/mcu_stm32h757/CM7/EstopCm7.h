/* =============================================================================
 * HYDRA-UMC - src/mcu_stm32h757/CM7/EstopCm7.h
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * The stop emitter of the CM7 of the H757 board (the machinery is EstopEmit_t of Common/estop_link.h): it asks the CM4 over the mailbox, reads the line of the CM4, takes the frames
 * of the stop that arrive on FDCAN1 and puts TRIP, ALIVE and RELEASE on identifier 0x001. See docs/ESTOP_CAN.md.
 *
 * Receive: the frames of the stop (0x001 and the ESTOP_STATE of the eight slots) go to RX FIFO1 of FDCAN1 (FdcanPlan_AddStopReceive, applied by the stack-bus stage of the start), so
 * the gateway, which reads RX FIFO0, never takes one as the answer of a request and never drops one. The mailbox is shared with the gateway: while `mailbox_busy` is set the query of
 * this step is not made (it counts as no answer, and the freshness of the last answer decides, as with any lost answer).
 *
 * Call EstopCm7_Step from the task of the highest priority every millisecond: it never waits for the gateway, and the only wait inside is the bounded one for the answer of the CM4.
 * The line has no default pin: HYDRA_ESTOP_LINE_CM7_PORT, HYDRA_ESTOP_LINE_CM7_PIN and HYDRA_ESTOP_LINE_CM7_CLOCK_ENABLE come from the netlist and the build stops without them. It is
 * read with a pull-down, so a line that nobody drives says stopped. OFF by default: with HYDRA_ESTOP_CM7 0 (as it ships) EstopCm7.c compiles to an empty unit. Not run on a board and
 * not a certified safety function: it never replaces a hardware emergency stop.
 * ========================================================================== */
#ifndef HYDRA_UMC_ESTOP_CM7_H
#define HYDRA_UMC_ESTOP_CM7_H

#ifndef HYDRA_ESTOP_CM7
#define HYDRA_ESTOP_CM7 0
#endif

#if HYDRA_ESTOP_CM7

#if !defined(HYDRA_ESTOP_LINE_CM7_PORT) || !defined(HYDRA_ESTOP_LINE_CM7_PIN) || !defined(HYDRA_ESTOP_LINE_CM7_CLOCK_ENABLE)
#error "the stop emitter needs the pin of the line from the netlist: HYDRA_ESTOP_LINE_CM7_PORT, HYDRA_ESTOP_LINE_CM7_PIN and HYDRA_ESTOP_LINE_CM7_CLOCK_ENABLE"
#endif

#include <stdint.h>

#include "stm32h7xx_hal.h"
#include "estop_link.h"

#define ESTOPCM7_STEP_MS 1u
#define ESTOPCM7_RX_PER_STEP 32u /* a bus that floods the FIFO cannot keep the step from deciding and sending */

typedef struct {
    FDCAN_HandleTypeDef *bus;            /* FDCAN1 as the stack-bus stage left it, started with the stop receive on FIFO1; NULL when that stage did not work */
    const IpcOps *ipc;                   /* the operations of this core on the mailbox */
    void *ipc_ctx;
    IpcMailbox_t *mailbox;
    const volatile uint8_t *mailbox_busy; /* set by the gateway around its use of the mailbox; NULL when there is no gateway */
    void (*pump)(uint32_t now_ms);       /* called before each step (the stop request of the display); may be NULL */
} EstopCm7Config;

typedef enum {
    ESTOPCM7_OK = 0,
    ESTOPCM7_E_ARGS = 1, /* the configuration, the operations of the mailbox or the mailbox are missing */
    ESTOPCM7_E_BUS = 2   /* no stack bus: nothing can be sent, so the boards stay latched by the silence */
} EstopCm7Status;

typedef struct {
    uint32_t rx_frames, rx_states, rx_ignored;
} EstopCm7Counters;

/* Configures the line and starts the emitter stopped. */
EstopCm7Status EstopCm7_Init(const EstopCm7Config *cfg, uint32_t now_ms);

/* One step: hands over the requests and the frames that arrived, decides and sends. Does nothing before a successful EstopCm7_Init. */
void EstopCm7_Step(uint32_t now_ms);

/* The stop sink of UiRuntimeTaskConfig: latches the stop at once. Returns 0 (the request is kept by the caller) while the emitter does not run. `ctx` is not used. */
int EstopCm7_RequestTrip(void *ctx, uint8_t reason, uint32_t now_ms);

/* NULL before a successful EstopCm7_Init. */
const EstopEmit_t *EstopCm7_Emitter(void);
const EstopCm7Counters *EstopCm7_Counters(void);

#endif /* HYDRA_ESTOP_CM7 */

#endif /* HYDRA_UMC_ESTOP_CM7_H */
