/* =============================================================================
 * HYDRA-UMC - src/mcu_stm32h757/CM7/UiTask.c
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * The binding of the interface library to Common/ui_glue.h; see UiTask.h.
 * ========================================================================== */
#include "UiTask.h"

#if HYDRA_UI_TASK

#ifdef HYDRA_UI_LIBRARY_DOUBLE
#include "lvgl_double.h" /* the host test: tests/stubs/ui_library, the names and shapes of the calls used here */
#else
#include "lvgl.h"
#endif

static UiGlue g_glue;
static UiTaskPorts g_ports;
static lv_display_t *g_display;
static lv_indev_t *g_indev;

static uint32_t UiTask_LibHandler(void *ctx)
{
    (void)ctx;
    return lv_timer_handler();
}

static void UiTask_LibTick(void *ctx, uint32_t ms)
{
    (void)ctx;
    lv_tick_inc(ms);
}

static void UiTask_LibFlushReady(void *ctx)
{
    (void)ctx;
    if (g_display != NULL) lv_display_flush_ready(g_display);
}

static int UiTask_Copy(void *ctx, const Dma2dJob *job)
{
    (void)ctx;
    return g_ports.copy_job(job);
}

static void UiTask_Flush(lv_display_t *disp, const lv_area_t *area, uint8_t *px_map)
{
    (void)disp;
    const UfpArea a = {area->x1, area->y1, area->x2, area->y2};
    (void)UiGlue_Flush(&g_glue, &a, (uint32_t)(uintptr_t)px_map); /* the library is told it is done in every case */
}

static void UiTask_Read(lv_indev_t *indev, lv_indev_data_t *data)
{
    (void)indev;
    const TouchSample s = UiGlue_Touch(&g_glue, g_ports.now_ms());
    data->point.x = s.x;
    data->point.y = s.y;
    data->state = s.pressed ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}

int UiTask_Init(const UiGlueConfig *cfg, const UiTaskPorts *ports, void *render_buf, void *render_buf2)
{
    if (cfg == NULL || ports == NULL || ports->now_ms == NULL || ports->copy_job == NULL || render_buf == NULL) return UIG_E_ARG;
    if (cfg->flush.buffers == 2u && render_buf2 == NULL) return UIG_E_ARG;
    g_ports = *ports;
    g_display = NULL;
    g_indev = NULL;

    const UiGlueOps ops = {UiTask_LibHandler, UiTask_LibTick, UiTask_LibFlushReady, UiTask_Copy, NULL, ports->touch_point};
    lv_init();
    const int rc = UiGlue_Start(&g_glue, cfg, &ops, g_ports.now_ms());
    if (rc != UIG_OK) return rc; /* nothing is created: the panel is dark and the machine goes on */

    g_display = lv_display_create(cfg->panel.width, cfg->panel.height);
    lv_display_set_color_format(g_display, cfg->panel.format == DISPLAY_FMT_ARGB8888 ? LV_COLOR_FORMAT_ARGB8888 : LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(g_display, render_buf, cfg->flush.buffers == 2u ? render_buf2 : NULL, g_glue.flush_plan.buffer_bytes, LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(g_display, UiTask_Flush);
    if (g_glue.touch_ok) {
        g_indev = lv_indev_create();
        lv_indev_set_type(g_indev, LV_INDEV_TYPE_POINTER);
        lv_indev_set_read_cb(g_indev, UiTask_Read);
    }
    return UIG_OK;
}

uint32_t UiTask_Step(void)
{
    if (g_ports.now_ms == NULL) return 0u;
    return UiGlue_Step(&g_glue, g_ports.now_ms());
}

const UiGlue *UiTask_State(void)
{
    return &g_glue;
}

#endif /* HYDRA_UI_TASK */
