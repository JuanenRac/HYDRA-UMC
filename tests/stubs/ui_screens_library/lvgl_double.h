/* =============================================================================
 * HYDRA-UMC Firmware - Host test double of the calls of the interface library (LVGL 9) that the screens use
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * Just the names and the shapes of the calls of the 9.x series that src/ui_h757/core/ui_lvgl.c uses to create and change objects, so that the screens compile with the plain host
 * compiler. The functions are declared here and defined by tests/test_ui_lvgl.c, which plays the library and records what the screens made. The library itself is not in this
 * repository (config/lvgl.cfg); the same two units are compiled against the real headers in the build of the library (tools/lvgl_pin.py --compile-screens).
 */
#ifndef HYDRA_UMC_HOST_STUB_LVGL_SCREENS_H
#define HYDRA_UMC_HOST_STUB_LVGL_SCREENS_H

#include <stdbool.h>
#include <stdint.h>

typedef struct lv_obj_t lv_obj_t;
typedef struct lv_font_t { int px; } lv_font_t;
typedef struct { uint32_t rgb; } lv_color_t;
typedef uint8_t lv_opa_t;
typedef uint32_t lv_style_selector_t;

enum { LV_OPA_TRANSP = 0, LV_OPA_COVER = 255 };
typedef enum { LV_ALIGN_TOP_LEFT = 1, LV_ALIGN_LEFT_MID = 4, LV_ALIGN_RIGHT_MID = 6, LV_ALIGN_CENTER = 9 } lv_align_t;
typedef enum { LV_TEXT_ALIGN_LEFT = 1, LV_TEXT_ALIGN_CENTER = 2 } lv_text_align_t;
typedef enum { LV_OBJ_FLAG_HIDDEN = 1, LV_OBJ_FLAG_CLICKABLE = 2, LV_OBJ_FLAG_SCROLLABLE = 4 } lv_obj_flag_t;
typedef enum { LV_EVENT_ALL = 0, LV_EVENT_PRESSED = 1, LV_EVENT_PRESS_LOST = 3, LV_EVENT_RELEASED = 8, LV_EVENT_CLICKED = 7 } lv_event_code_t;

typedef struct lv_event_t lv_event_t;
typedef struct lv_event_dsc_t lv_event_dsc_t;
typedef void (*lv_event_cb_t)(lv_event_t *e);

static inline lv_color_t lv_color_hex(uint32_t rgb)
{
    lv_color_t color;
    color.rgb = rgb;
    return color;
}

lv_obj_t *lv_obj_create(lv_obj_t *parent);
lv_obj_t *lv_label_create(lv_obj_t *parent);
lv_obj_t *lv_image_create(lv_obj_t *parent);
void lv_screen_load(lv_obj_t *screen);

void lv_obj_set_pos(lv_obj_t *obj, int32_t x, int32_t y);
void lv_obj_set_size(lv_obj_t *obj, int32_t w, int32_t h);
void lv_obj_set_width(lv_obj_t *obj, int32_t w);
void lv_obj_align(lv_obj_t *obj, lv_align_t align, int32_t x_ofs, int32_t y_ofs);
void lv_obj_set_hidden(lv_obj_t *obj, bool en);
void lv_obj_set_clickable(lv_obj_t *obj, bool en);
void lv_obj_set_scrollable(lv_obj_t *obj, bool en);
lv_event_dsc_t *lv_obj_add_event_cb(lv_obj_t *obj, lv_event_cb_t cb, lv_event_code_t filter, void *user_data);
lv_event_code_t lv_event_get_code(lv_event_t *e);
void *lv_event_get_user_data(lv_event_t *e);

void lv_obj_set_style_pad_all(lv_obj_t *obj, int32_t value, lv_style_selector_t selector);
void lv_obj_set_style_radius(lv_obj_t *obj, int32_t value, lv_style_selector_t selector);
void lv_obj_set_style_border_width(lv_obj_t *obj, int32_t value, lv_style_selector_t selector);
void lv_obj_set_style_border_color(lv_obj_t *obj, lv_color_t value, lv_style_selector_t selector);
void lv_obj_set_style_bg_color(lv_obj_t *obj, lv_color_t value, lv_style_selector_t selector);
void lv_obj_set_style_bg_opa(lv_obj_t *obj, lv_opa_t value, lv_style_selector_t selector);
void lv_obj_set_style_text_color(lv_obj_t *obj, lv_color_t value, lv_style_selector_t selector);
void lv_obj_set_style_text_font(lv_obj_t *obj, const lv_font_t *value, lv_style_selector_t selector);
void lv_obj_set_style_text_align(lv_obj_t *obj, lv_text_align_t value, lv_style_selector_t selector);

void lv_label_set_text(lv_obj_t *obj, const char *text);
void lv_image_set_src(lv_obj_t *obj, const void *src);

#endif /* HYDRA_UMC_HOST_STUB_LVGL_SCREENS_H */
