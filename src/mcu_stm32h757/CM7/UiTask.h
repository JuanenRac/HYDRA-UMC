/* =============================================================================
 * HYDRA-UMC - src/mcu_stm32h757/CM7/UiTask.h
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * The binding of the interface library (LVGL 9, pinned by config/lvgl.cfg) to the display chain of the CM7: it creates the display with the render buffer of the plan of
 * Common/ui_flush_plan.h, the flush callback that copies each finished area into the frame buffer, and the pointer input read from the touch controller, and it hands the library the
 * tick and the pace of Common/ui_tick_plan.h. All the decisions are in Common/ui_glue.h (tested on the host with doubles); this file only translates the calls of the library into
 * the calls of the glue and back. It does not call any driver itself: the board passes the copy of a DMA2D job (DisplayLtdc_RunJob) and the clock in milliseconds, and builds the
 * configuration (panel, plan, table of config/panel.cfg, the operations of the DSI host, the I2C bus of the touch controller) from the files of config/. OFF by default: with
 * HYDRA_UI_TASK 0 (as it ships) UiTask.c compiles to an empty unit and the library is not even linked. Not run on a board: the picture and the touch on the real panel are the checks
 * that remain.
 * ========================================================================== */
#ifndef HYDRA_UMC_UI_TASK_H
#define HYDRA_UMC_UI_TASK_H

#ifndef HYDRA_UI_TASK
#define HYDRA_UI_TASK 0
#endif

#if HYDRA_UI_TASK

#include <stdint.h>

#include "ui_glue.h"

typedef struct {
    uint32_t (*now_ms)(void);             /* the millisecond counter of the board */
    int (*copy_job)(const Dma2dJob *job); /* runs one DMA2D copy and waits; 0 on success (DisplayLtdc_RunJob == DISPLAYLTDC_OK) */
    void (*touch_point)(int x, int y, int pressed); /* may be NULL; every point of each touch frame (UiRuntimeTask_TouchPoint) */
} UiTaskPorts;

/* Starts the panel, creates the display and the input of the library. `render_buf` (and `render_buf2` when the configuration asks for two buffers) hold the bytes of
 * UfpPlan.buffer_bytes, word aligned. Returns UIG_OK, or the code of the glue: UIG_E_ARG / UIG_E_CONFIG (nothing was touched), UIG_E_PANEL (the panel did not start: no display is
 * created and UiTask_Step does nothing). */
int UiTask_Init(const UiGlueConfig *cfg, const UiTaskPorts *ports, void *render_buf, void *render_buf2);

/* One pass of the interface task: the sleep, in ms, until the next one (0 when the interface does not run). */
uint32_t UiTask_Step(void);

/* The state of the glue (counters, panel error), for the health report and the tests. */
const UiGlue *UiTask_State(void);

#endif /* HYDRA_UI_TASK */

#endif /* HYDRA_UMC_UI_TASK_H */
