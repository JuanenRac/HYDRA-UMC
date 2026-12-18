/* =============================================================================
 * HYDRA-UMC Firmware - src/ui_h757/core/ui_lvgl.h
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * The LVGL screens of the interface of the STM32H757: the objects of every widget of src/ui_h757/spec/ui_spec.json and what they say. The code that creates them is generated
 * (ui_lvgl_screens.c, tools/ui_lvgl_gen.py) and calls UiLvgl_Container and UiLvgl_Make of ui_lvgl.c; this file holds the types of both and the calls the interface task uses:
 *
 *   UiLvgl_Build   creates the objects and loads the screen of the library; a failed creation leaves the screens "not ready" and every other call does nothing
 *   UiLvgl_Apply   brings every object of the screen on show into line with the view-model (ui_core.h): texts of the language of the state, enabled and disabled buttons, the tone
 *                  of every status, the selected tab, the banner, the list of alarms. It changes only what changed since the call before
 *   UiLvgl_SetReading, UiLvgl_SetImage   what the view-model does not know: a measurement (the position, the temperatures, the uptime), the digits of the PIN pad, the camera picture
 *   UiLvgl_Read    what a signal reads as and in which tone (the same table tools/ui_faces.py gives the reference rendering; pure, no library call)
 *
 * A touch on a widget with an action is reported to ports.touch with the id of the action of ui_screens.h (UI_ACTID_*), `down` 1 on the press and 0 on the release or when the
 * finger leaves the widget. The screens never send the stop themselves: the board connects the port to ui_runtime_touch, whose stop path does not wait for anything of this file.
 * No malloc: the objects are the library's, the records are the caller's UiLvgl. OFF by default: with HYDRA_UI_LVGL_SCREENS 0 (as it ships) the two units compile to nothing.
 * Nothing here has run on a board. Evidence: simulator (tests/test_ui_lvgl.c against a double of the library).
 * ========================================================================== */
#ifndef UI_LVGL_H
#define UI_LVGL_H

#ifndef HYDRA_UI_LVGL_SCREENS
#define HYDRA_UI_LVGL_SCREENS 0
#endif

#if HYDRA_UI_LVGL_SCREENS

#include <stddef.h>
#include <stdint.h>

#ifdef HYDRA_UI_LIBRARY_DOUBLE
#include "lvgl_double.h" /* the host test: tests/stubs/ui_screens_library, the names and shapes of the calls used here */
#else
#include "lvgl.h"
#endif

#include "ui_core.h"
#include "ui_lvgl_config.h"
#include "ui_screens.h"

#ifdef __cplusplus
extern "C" {
#endif

#define UILV_GLOBAL 255u /* the screen field of a widget that is on every screen */

enum { UILV_OK = 0, UILV_E_ARG = 1, UILV_E_CREATE = 2 };

/* The roles of the fonts, with the heights of config/ui_lvgl.cfg (UILV_PX_*): the board hands the library one font of each; a NULL one leaves the default font of the library. */
typedef enum {
    UILV_FONT_LABEL = 0, UILV_FONT_VALUE, UILV_FONT_BUTTON, UILV_FONT_BANNER, UILV_FONT_TAB, UILV_FONT_NOTE, UILV_FONT_STOP, UILV_FONT_COUNT
} UiLvglFont;

typedef struct {
    void (*touch)(void *ctx, uint8_t action, int down); /* action: UI_ACTID_* */
    void *ctx;
    const lv_font_t *fonts[UILV_FONT_COUNT];
} UiLvglPorts;

/* One widget as the generated code hands it over: the rectangle, the texts (UI_NO_TEXT for none), the signals, the action (UI_NO_ACTION_ID), the flags of ui_screens.h, how its
 * value takes a tone (UILV_TM_*) and the screen that owns it (UILV_GLOBAL for none). */
typedef struct {
    uint16_t x, y, w, h;
    uint16_t label, hint, unit;
    uint8_t signal, value_signal, action, flags, tone_mode, screen;
} UiLvglSpec;

struct UiLvgl;

typedef struct {
    UiLvglSpec spec;
    struct UiLvgl *ui;
    lv_obj_t *box;       /* the widget itself */
    lv_obj_t *text;      /* the main label */
    lv_obj_t *cap;       /* the caption over a value, the hint of a button or of a toggle */
    lv_obj_t *mark;      /* the bar under a tab, the pill of a toggle, the picture of the camera */
    lv_obj_t *mark_text; /* the text of the pill of a toggle */
    uint32_t hash;       /* what was last written: nothing is written again while it stays */
    uint8_t kind;        /* UI_WK_* */
    uint8_t painted;
} UiLvglWidget;

typedef struct UiLvgl {
    UiLvglPorts ports;
    lv_obj_t *root;
    lv_obj_t *screen_box[UI_SCREEN_TABLE_COUNT];
    UiLvglWidget w[UI_WIDGET_TOTAL];
    lv_obj_t *alarm_box[UILV_ALARM_ROWS];
    lv_obj_t *alarm_text[UILV_ALARM_ROWS];
    uint32_t alarm_hash[UILV_ALARM_ROWS];
    uint8_t alarm_painted[UILV_ALARM_ROWS];
    lv_obj_t *image_obj;
    const void *image_src;
    char reading_text[UI_SIG_COUNT][UILV_READING_MAX];
    uint8_t reading_tone[UI_SIG_COUNT];
    uint8_t reading_set[UI_SIG_COUNT];
    uint16_t count; /* slots made */
    uint8_t shown;  /* the screen on show, 255 for none */
    uint8_t ready;
} UiLvgl;

/* What a signal reads as: the text (in the language of the state) and the tone (UILV_TONE_*). */
typedef struct {
    char text[UILV_TEXT_MAX];
    uint8_t tone;
} UiLvglFace;

/* Creates every object and loads the screen into the library. UILV_E_ARG: nothing was touched. UILV_E_CREATE: an object could not be created, the screens are not ready and Apply does
 * nothing (the panel stays as it is; the machine and its stop do not depend on this). */
int UiLvgl_Build(UiLvgl *ui, const UiLvglPorts *ports);

/* Brings the screen on show into line with the state: shows the screen of `st->screen` and writes what changed. Does nothing when the screens are not ready. */
void UiLvgl_Apply(UiLvgl *ui, const ui_state_t *st);

/* A reading of a signal the view-model does not compute, as text and tone (UILV_TONE_*); shown by the widgets bound to it at the next Apply. Text longer than UILV_READING_MAX - 1
 * bytes is cut. A signal of the Jetson reads as "--" while the Jetson is away, whatever was set. */
void UiLvgl_SetReading(UiLvgl *ui, unsigned signal, const char *text, unsigned tone);

/* The picture of the camera (an image descriptor of the library that stays valid), or NULL for none; shown only while the Jetson answers. */
void UiLvgl_SetImage(UiLvgl *ui, const void *src);

/* What `signal` reads as in the state. A signal that is not known reads as an empty plain text. */
void UiLvgl_Read(const UiLvgl *ui, const ui_state_t *st, unsigned signal, UiLvglFace *out);

/* For the generated code. */
int UiLvgl_Container(UiLvgl *ui, unsigned screen);
int UiLvgl_Make(UiLvgl *ui, unsigned slot, lv_obj_t *parent, unsigned kind, const UiLvglSpec *spec);
int UiLvgl_BuildScreens(UiLvgl *ui);

/* The tables the generated code writes from the view-model and the texts. */
extern const uint16_t uilv_mode_text[UILV_MODE_COUNT];
extern const uint8_t uilv_mode_tone[UILV_MODE_COUNT];
extern const uint16_t uilv_banner_text[UILV_BANNER_COUNT];
extern const uint8_t uilv_banner_tone[UILV_BANNER_COUNT];
extern const uint16_t uilv_alarm_text[UILV_ALARM_COUNT];
extern const uint8_t uilv_alarm_tone[UILV_ALARM_COUNT];
extern const uint8_t uilv_alarm_level[UILV_ALARM_COUNT];
extern const uint16_t uilv_zone_text[UILV_ZONE_COUNT];

#ifdef __cplusplus
}
#endif

#endif /* HYDRA_UI_LVGL_SCREENS */

#endif /* UI_LVGL_H */
