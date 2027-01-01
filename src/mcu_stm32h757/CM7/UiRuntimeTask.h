/* =============================================================================
 * HYDRA-UMC - src/mcu_stm32h757/CM7/UiRuntimeTask.h
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * The task of the interface on the CM7 of the H757 board: the one place that joins the runtime of the interface (src/ui_h757/core/ui_runtime.h) to what the board gives it. It does
 * not touch a register: the clock, the link to the Jetson, the F-RAM bus of the PIN, the inputs of the bus and the brain and the sending of the commands come in as the
 * configuration below, so tests/test_ui_runtime_task.c runs it against doubles.
 *   UiRuntimeTask_Init      checks the configuration, builds the store of the operator PIN over the F-RAM bus (a missing bus means a PIN that is never accepted, never one that is),
 *                           starts the runtime with its ports and finds the STOP button in the table of the screens. A configuration that is refused leaves the task not running.
 *   UiRuntimeTask_Step      one pass: the inputs of the bus and of the brain go to the view-model, then the poll of the link; it returns the sleep in ms until the next pass (0 when
 *                           the task does not run). The check of the PIN is a long job of this task and sits at its priority, below the stack task (config/ui_runtime_task.cfg).
 *   UiRuntimeTask_Touch     the touch port of the screens (UiLvglPorts.touch): the action of a button, press or release.
 *   UiRuntimeTask_TouchPoint  the fast path of STOP: a point of the touch controller inside the STOP button leaves a request at once, without the library, the drawing, the link or
 *                           the PIN. It is made to be called from the touch interrupt or from a task above the interface.
 *   UiRuntimeTask_TakeStop  the other side of the request: the stack task (the one that sends the frames of the stop, period 1 ms) asks for it every pass and, when it gets 1, puts the
 *                           stop frame on the bus with the reason. Nothing here waits, allocates or loops.
 *   UiRuntimeTask_PumpStop  that stack side as a function: it takes the request and hands it to the stop sink of the configuration (on the board, EstopEmit_RequestTrip of
 *                           Common/estop_link.h), keeping it until the sink takes it. The task of the stop emitter (EstopCm7.h) calls it every step and is the sink; in a build without
 *                           it (HYDRA_ESTOP_CM7 0) nothing calls it and the request is kept.
 * FAIL CLOSED: if the interface does not start, or stops being fed, nothing of the machine changes: the physical stop input, the stack bus and the other tasks do not depend on this
 * unit. OFF by default: with HYDRA_UI_RUNTIME_CM7 0 (as it ships) UiRuntimeTask.c compiles to an empty unit and nothing in main of the CM7 calls it. Not run on a board: the touch to
 * stop-frame time on a logic analyser is the check that remains (bench row 53 of docs/BENCH_TESTS.md).
 * ========================================================================== */
#ifndef HYDRA_UMC_UI_RUNTIME_TASK_H
#define HYDRA_UMC_UI_RUNTIME_TASK_H

#ifndef HYDRA_UI_RUNTIME_CM7
#define HYDRA_UI_RUNTIME_CM7 0
#endif

#if HYDRA_UI_RUNTIME_CM7

#include <stdint.h>

#include "fram_i2c.h"
#include "ui_config.h"
#include "ui_runtime.h"

/* the starting values of config/ui_runtime_task.cfg and of the [pin] section of config/ui.cfg (tests/test_ui_runtime_task.py keeps them equal to the files) */
#define URT_STEP_MS 5u
#define URT_TASK_PRIORITY 1u        /* above the idle task; the stack task and the gateway are above it (tools/ui_sched_sim.py) */
#define URT_TASK_STACK_FACTOR 4u    /* times configMINIMAL_STACK_SIZE */
#define URT_PICTURE_BYTES 49152u
#define URT_PIN_ITERATIONS 10000u
#define URT_PIN_MIN_DIGITS 4u
#define URT_PIN_MAX_DIGITS 8u

typedef enum {
    URT_OK = 0,
    URT_E_ARGS = 1,   /* the clock or the picture buffer is missing: nothing was touched */
    URT_E_CONFIG = 2, /* the table of the screens has no STOP button: the task does not run */
    URT_E_NO_TOUCH = 3 /* nothing feeds the touch into the task: a STOP button that no finger reaches is not shown, the task does not run */
} UiRuntimeTaskStatus;

/* What the board reads for the view-model on every pass. */
typedef struct {
    int bus_off;       /* the stack bus is off */
    int tx_errors;     /* the error counters of the stack bus */
    int rx_errors;
    int estop_latched; /* the brain reports the stop latched */
    int moving;        /* the brain reports motion */
} UiRuntimeInputs;

typedef struct {
    uint32_t (*now_ms)(void);                                /* the millisecond counter of the board (required) */
    const ui_config_t *ui;                                   /* NULL: UI_CONFIG_DEFAULT */
    uint8_t *picture;                                        /* the buffer of the camera picture (required) */
    uint32_t picture_capacity;
    int stop_touch_wired;                                    /* 1 only when the caller has connected a touch controller to UiRuntimeTask_TouchPoint; 0 (as Defaults leaves it): Init refuses */
    const FramI2cBus_t *fram_bus;                            /* the bus of the F-RAM of the PIN; NULL: the store reads as unavailable and no PIN is accepted */
    ui_link_transact_t spi_transact;                         /* one exchange with the Jetson; NULL: the panel runs degraded when the grace of the start is over */
    void *spi_context;
    void (*inputs)(void *ctx, UiRuntimeInputs *in);          /* may be NULL: the view-model then gets no bus, brain or motion news */
    void *inputs_ctx;
    void (*send_release)(void *ctx);                         /* the three below may be NULL: that command is then not sent */
    void (*send_jog)(void *ctx, uint8_t action);
    void (*save_setting)(void *ctx, uint8_t key, uint8_t value);
    void *port_ctx;
    void (*kick)(void);                                      /* the watchdog refresh at the end of a pass (may be NULL) */
    int (*stop_sink)(void *ctx, uint8_t reason, uint32_t now_ms); /* where UiRuntimeTask_PumpStop hands a stop request: 1 when it was taken, 0 when it was not (it is offered again on the next pass); NULL: nowhere, the request is kept */
    void *stop_ctx;
    const uint8_t *pin_order_key;                            /* the 32 bytes the board was given to check the order that resets the PIN; NULL (as it ships): no order is asked for */
    uint32_t pin_order_period_ms;                            /* how often it asks, and how many times it sends the result (config/pin_order.cfg) */
    uint32_t pin_order_attempts;
} UiRuntimeTaskConfig;

/* the starting values of config/pin_order.cfg (tests/test_ui_runtime_task.py keeps them equal to the file) */
#define URT_PIN_ORDER_PERIOD_MS 1000u
#define URT_PIN_ORDER_ATTEMPTS 3u

/* Fills the configuration with the starting values: the default configuration of the view-model and no optional piece. */
void UiRuntimeTask_Defaults(UiRuntimeTaskConfig *cfg, uint32_t (*now_ms)(void), uint8_t *picture, uint32_t picture_capacity);

UiRuntimeTaskStatus UiRuntimeTask_Init(const UiRuntimeTaskConfig *cfg);

/* The sleep in ms until the next pass; 0 when the task does not run. */
uint32_t UiRuntimeTask_Step(void);

/* The action of a button as the screens report it (UI_ACTID_*), `down` 1 on the press and 0 on the release. Does nothing when the task does not run. */
void UiRuntimeTask_Touch(void *ctx, uint8_t action, int down);

/* A point of the touch controller. Leaves a stop request when it falls on the STOP button, `pressed` 1. Does nothing else, and nothing when the task does not run. */
void UiRuntimeTask_TouchPoint(int x, int y, int pressed);

/* 1 and the reason when a stop request is waiting (it is cleared); 0 otherwise. */
int UiRuntimeTask_TakeStop(uint8_t *reason);

/* One pass of the stack side of the stop: call it every pass (1 ms) of the task that runs the stop emitter, just before the step of the emitter. It takes the request that the touch
 * left (UiRuntimeTask_TakeStop) and offers it, with its reason, to the stop sink of the configuration, which latches the stop frame to go out in that same pass. A request that the sink does
 * not take (or that has no sink) is HELD with its reason and offered again on every pass: it is never dropped, never waits and never loops. 1 when a stop was taken by the sink in this
 * pass; 0 otherwise (also when the task does not run). */
int UiRuntimeTask_PumpStop(uint32_t now_ms);

/* 1 while a request was taken from the touch and the sink has not taken it yet. */
int UiRuntimeTask_StopHeld(void);

/* How many requests the sink took, and how many offers it refused (or that had no sink), since the start. */
uint32_t UiRuntimeTask_StopDelivered(void);
uint32_t UiRuntimeTask_StopRefused(void);

/* 1 once UiRuntimeTask_Init returned URT_OK. */
int UiRuntimeTask_Running(void);

/* The runtime, for the health report and the tests. */
const ui_runtime_t *UiRuntimeTask_Runtime(void);

/* How many stop requests were left since the start. */
uint32_t UiRuntimeTask_StopRequests(void);

#endif /* HYDRA_UI_RUNTIME_CM7 */

#endif /* HYDRA_UMC_UI_RUNTIME_TASK_H */
