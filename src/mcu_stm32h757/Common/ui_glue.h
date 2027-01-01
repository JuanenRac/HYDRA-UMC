/* =============================================================================
 * HYDRA-UMC Firmware - src/mcu_stm32h757/Common/ui_glue.h
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * ui_glue.h - the pieces of the display chain tied together in one place (HAL-free, host-testable, independent of the interface library): the start-up of the panel
 * (panel_start.h), the tick and the pace of the library (ui_tick_plan.h), the render buffer and the copy of each finished area into the frame buffer (ui_flush_plan.h) and the touch
 * input (touch_gt911.h). Everything that touches the board or the library comes through the function pointers of UiGlueOps, so the same code runs against the real drivers (CM7/UiTask.c)
 * and against the doubles of tests/test_ui_glue.c.
 *
 * What it guarantees, and tests/test_ui_glue.c checks against the doubles:
 *  - a bad configuration is refused before anything is touched (the panel is not reset);
 *  - a panel that does not start, or a driver that does not answer, leaves the interface DEGRADED: nothing is drawn and nothing waits, and the stop path of the machine, which does
 *    not use this file, is not affected;
 *  - the library is never left waiting for a flush: a refused area or a failed copy still ends with the flush-ready call;
 *  - a stall of the task is fed to the library as at most the catch-up of config/lvgl.cfg, and the sleep stays between its two bounds;
 *  - a touch controller that does not answer, or answers badly, gives a RELEASED sample, never a press that stays;
 *  - a touch controller that does not answer at start leaves the display working without touch.
 * OFF by default: nothing calls this file unless CM7/UiTask.c is built (HYDRA_UI_TASK 1). Evidence: simulator; nothing here has run on a board.
 * ============================================================================= */
#ifndef HYDRA_UMC_UI_GLUE_H
#define HYDRA_UMC_UI_GLUE_H

#include <stdint.h>
#include <string.h>

#include "display_plan.h"
#include "panel_start.h"
#include "touch_gt911.h"
#include "ui_flush_plan.h"
#include "ui_tick_plan.h"

#define UIG_TOUCH_POLL_MIN_MS 1UL
#define UIG_TOUCH_POLL_MAX_MS 1000UL

#define UIG_OK 0
#define UIG_E_ARG 1
#define UIG_E_CONFIG 2 /* a plan was refused: the tick, the render buffer, the touch numbers or the poll time */
#define UIG_E_PANEL 3  /* the start-up of the panel failed: the interface is degraded */
#define UIG_E_STATE 4  /* not started, or degraded */
#define UIG_E_AREA 5   /* the library gave an area that is not inside the picture */
#define UIG_E_DMA 6    /* the copy into the frame buffer failed */

typedef struct {
    uint32_t (*lib_handler)(void *ctx);              /* the timer handler of the library: the ms it can wait, or UTP_NO_TIMER_READY */
    void (*lib_tick)(void *ctx, uint32_t ms);        /* tells the library how many ms went by */
    void (*lib_flush_ready)(void *ctx);              /* tells the library that the area it gave is done (also when it was not drawn) */
    int (*dma_copy)(void *ctx, const Dma2dJob *job); /* the copy into the frame buffer, finished when it returns; 0 on success */
    void *ctx;
    void (*touch_point)(int x, int y, int pressed); /* may be NULL; else given every point of each new touch frame (the fast path of STOP, UiRuntimeTask_TouchPoint) */
} UiGlueOps;

typedef struct {
    UtpConfig tick;
    UfpConfig flush;
    DisplayPanel panel;
    DisplayPlan display; /* from Display_PlanMake for the frame buffer */
    const PanelStep *init_steps;
    uint32_t init_count;
    PanelTiming panel_timing;
    PanelOps panel_ops;
    uint8_t use_touch;
    Gt911Config touch;
    Gt911Bus touch_bus;
    uint32_t touch_poll_ms; /* 1..1000 */
} UiGlueConfig;

typedef struct {
    uint32_t stalls;          /* the task was late by more than the catch-up */
    uint32_t flushes;         /* areas copied */
    uint32_t flush_refused;   /* areas the plan refused */
    uint32_t flush_failed;    /* copies the driver refused */
    uint32_t touch_polls;
    uint32_t touch_errors;    /* a poll that failed: a released sample was given */
} UiGlueCounters;

typedef struct {
    UiGlueConfig cfg;
    UiGlueOps ops;
    UfpPlan flush_plan;
    UtpState tick_state;
    Gt911State touch_state;
    TouchSample sample;
    uint32_t last_touch_ms;
    uint8_t started, degraded, touch_ok;
    int panel_error;        /* PANEL_* of the start-up, 0 when it went well */
    uint32_t panel_failed_step;
    UiGlueCounters n;
} UiGlue;

/* Checks every number and then starts the panel. UIG_E_ARG / UIG_E_CONFIG: nothing was touched. UIG_E_PANEL: the panel start-up failed (panel_error and panel_failed_step say how),
 * the interface is degraded and the other calls do nothing. A touch controller that does not answer is not an error: the display works without it (touch_ok is 0). */
static inline int UiGlue_Start(UiGlue *g, const UiGlueConfig *cfg, const UiGlueOps *ops, uint32_t now_ms)
{
    int rc;
    if (!g || !cfg || !ops || !ops->lib_handler || !ops->lib_tick || !ops->lib_flush_ready || !ops->dma_copy) return UIG_E_ARG;
    memset(g, 0, sizeof *g);
    if (Utp_Check(&cfg->tick) != UTP_OK) return UIG_E_CONFIG;
    if (cfg->touch_poll_ms < UIG_TOUCH_POLL_MIN_MS || cfg->touch_poll_ms > UIG_TOUCH_POLL_MAX_MS) return UIG_E_CONFIG;
    if (UfpPlan_Make(&cfg->panel, &cfg->flush, &g->flush_plan) != UFP_OK) return UIG_E_CONFIG;
    if (cfg->use_touch && Gt911_Check(&cfg->touch) != GT911_OK) return UIG_E_CONFIG;
    g->cfg = *cfg;
    g->ops = *ops;
    (void)Utp_Init(&g->tick_state, now_ms);
    g->last_touch_ms = now_ms;
    g->started = 1u;

    rc = Panel_Start(&g->cfg.panel_ops, &g->cfg.panel_timing, g->cfg.init_steps, g->cfg.init_count, &g->panel_failed_step);
    if (rc != PANEL_OK) {
        g->panel_error = rc;
        g->degraded = 1u;
        return rc == PANEL_E_ARG ? UIG_E_ARG : UIG_E_PANEL;
    }
    g->touch_ok = (uint8_t)(g->cfg.use_touch && Gt911_Probe(&g->cfg.touch_bus, &g->cfg.touch) == GT911_OK);
    return UIG_OK;
}

static inline int UiGlue_Running(const UiGlue *g)
{
    return g && g->started && !g->degraded;
}

/* One pass of the interface task. Returns how long to sleep before the next one (the library's answer held between the two bounds); 0 when the interface is not running. */
static inline uint32_t UiGlue_Step(UiGlue *g, uint32_t now_ms)
{
    uint32_t feed = 0u;
    if (!UiGlue_Running(g)) return 0u;
    if (Utp_Tick(&g->tick_state, &g->cfg.tick, now_ms, &feed) == UTP_CLAMPED) g->n.stalls++;
    if (feed) g->ops.lib_tick(g->ops.ctx, feed);
    return Utp_SleepMs(&g->cfg.tick, g->ops.lib_handler(g->ops.ctx));
}

/* The flush callback of the library: the area in the library's inclusive coordinates and the address of its render buffer. The library is always told it is done. */
static inline int UiGlue_Flush(UiGlue *g, const UfpArea *area, uint32_t src_addr)
{
    Dma2dJob job;
    int rc;
    if (!g || !area) return UIG_E_ARG;
    if (!UiGlue_Running(g)) {
        g->ops.lib_flush_ready(g->ops.ctx);
        return UIG_E_STATE;
    }
    rc = UfpPlan_FlushJob(&g->cfg.display, &g->cfg.panel, area, src_addr, &job);
    if (rc != UFP_OK) {
        g->n.flush_refused++;
        g->ops.lib_flush_ready(g->ops.ctx);
        return rc == UFP_E_AREA ? UIG_E_AREA : UIG_E_CONFIG;
    }
    if (g->ops.dma_copy(g->ops.ctx, &job) != 0) {
        g->n.flush_failed++;
        g->ops.lib_flush_ready(g->ops.ctx);
        return UIG_E_DMA;
    }
    g->n.flushes++;
    g->ops.lib_flush_ready(g->ops.ctx);
    return UIG_OK;
}

/* The input callback of the library: the last sample, asked of the controller at most every touch_poll_ms. Any failure of the controller gives a released sample. */
static inline TouchSample UiGlue_Touch(UiGlue *g, uint32_t now_ms)
{
    TouchSample out = {0u, 0u, 0u};
    if (!UiGlue_Running(g) || !g->touch_ok) return out;
    if ((uint32_t)(now_ms - g->last_touch_ms) >= g->cfg.touch_poll_ms) {
        g->last_touch_ms = now_ms;
        g->n.touch_polls++;
        Gt911Points all;
        all.count = 0u;
        if (Gt911_PollAll(&g->cfg.touch_bus, &g->cfg.touch, &g->touch_state, &g->sample, g->ops.touch_point ? &all : 0) > GT911_NODATA) {
            g->n.touch_errors++;
            g->touch_state.last.pressed = 0u; /* a controller that fails never leaves a press behind */
            g->sample.pressed = 0u;
        }
        for (uint8_t i = 0u; i < all.count; i++) g->ops.touch_point((int)all.point[i].x, (int)all.point[i].y, 1);
    }
    return g->sample;
}

#endif /* HYDRA_UMC_UI_GLUE_H */
