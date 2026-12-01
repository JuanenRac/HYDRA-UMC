/* =============================================================================
 * HYDRA-UMC Firmware - Host test double of the calls of the interface library (LVGL 9) that the binding uses
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * Just the names and the shapes of the calls of the 9.x series that src/mcu_stm32h757/CM7/UiTask.c uses, so that the binding compiles with the plain host compiler. The functions are
 * declared here and defined by tests/test_ui_task.c, which plays the library and records what the binding did. The library itself is not in this repository (config/lvgl.cfg).
 */
#ifndef HYDRA_UMC_HOST_STUB_LVGL_H
#define HYDRA_UMC_HOST_STUB_LVGL_H

#include <stdint.h>

typedef struct { int32_t x1, y1, x2, y2; } lv_area_t;
typedef struct { int32_t x, y; } lv_point_t;
typedef struct lv_display_t { int id; } lv_display_t;
typedef struct lv_indev_t { int id; } lv_indev_t;

typedef enum { LV_COLOR_FORMAT_RGB565 = 18, LV_COLOR_FORMAT_ARGB8888 = 16 } lv_color_format_t;
typedef enum { LV_DISPLAY_RENDER_MODE_PARTIAL = 0 } lv_display_render_mode_t;
typedef enum { LV_INDEV_TYPE_POINTER = 1 } lv_indev_type_t;
typedef enum { LV_INDEV_STATE_RELEASED = 0, LV_INDEV_STATE_PRESSED = 1 } lv_indev_state_t;

typedef struct { lv_point_t point; lv_indev_state_t state; } lv_indev_data_t;

typedef void (*lv_display_flush_cb_t)(lv_display_t *disp, const lv_area_t *area, uint8_t *px_map);
typedef void (*lv_indev_read_cb_t)(lv_indev_t *indev, lv_indev_data_t *data);

void lv_init(void);
lv_display_t *lv_display_create(int32_t hor_res, int32_t ver_res);
void lv_display_set_color_format(lv_display_t *disp, lv_color_format_t color_format);
void lv_display_set_buffers(lv_display_t *disp, void *buf1, void *buf2, uint32_t buf_size, lv_display_render_mode_t render_mode);
void lv_display_set_flush_cb(lv_display_t *disp, lv_display_flush_cb_t flush_cb);
void lv_display_flush_ready(lv_display_t *disp);
lv_indev_t *lv_indev_create(void);
void lv_indev_set_type(lv_indev_t *indev, lv_indev_type_t indev_type);
void lv_indev_set_read_cb(lv_indev_t *indev, lv_indev_read_cb_t read_cb);
void lv_tick_inc(uint32_t tick_period);
uint32_t lv_timer_handler(void);

#endif /* HYDRA_UMC_HOST_STUB_LVGL_H */
