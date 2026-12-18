/* =============================================================================
 * HYDRA-UMC Firmware - src/ui_h757/core/ui_lvgl.c
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * The LVGL screens of the interface of the STM32H757; see ui_lvgl.h. The reading of every signal (UiLvgl_Read) repeats tools/ui_faces.py line by line, the one the reference
 * rendering draws from, and tests/test_ui_lvgl.c compares what the objects say with the faces that tool wrote into src/ui_h757/test/ui_lvgl_vectors.h.
 * ========================================================================== */
#include "ui_lvgl.h"

#if HYDRA_UI_LVGL_SCREENS

#include <string.h>

typedef struct {
    char text[UILV_TEXT_MAX];
    char cap[UILV_TEXT_MAX];
    char aux[UILV_READING_MAX];
    uint32_t fill, ink, cap_ink, mark_fill;
    uint8_t flag;
} UiLvglLook;

/* ---- text ---- */
static size_t uilv_put(char *out, size_t cap, size_t at, const char *text)
{
    if (text == NULL) text = "";
    while (*text != '\0' && at + 1u < cap) out[at++] = *text++;
    out[at] = '\0';
    return at;
}

static size_t uilv_put_u64(char *out, size_t cap, size_t at, uint64_t value)
{
    char digits[21];
    unsigned n = 0u;
    do {
        digits[n++] = (char)('0' + (unsigned)(value % 10u));
        value /= 10u;
    } while (value != 0u);
    while (n > 0u && at + 1u < cap) out[at++] = digits[--n];
    out[at] = '\0';
    return at;
}

static const char *uilv_text(const ui_state_t *st, unsigned id)
{
    const unsigned lang = st->language < UI_LANG_COUNT ? st->language : 0u;
    return id < (unsigned)UI_T_COUNT ? ui_texts[id][lang] : "";
}

static void uilv_say(UiLvglFace *f, const ui_state_t *st, unsigned id, unsigned tone)
{
    (void)uilv_put(f->text, UILV_TEXT_MAX, 0u, uilv_text(st, id));
    f->tone = (uint8_t)tone;
}

static void uilv_say_raw(UiLvglFace *f, const char *text, unsigned tone)
{
    (void)uilv_put(f->text, UILV_TEXT_MAX, 0u, text);
    f->tone = (uint8_t)tone;
}

static void uilv_say_num(UiLvglFace *f, uint64_t value, unsigned tone)
{
    (void)uilv_put_u64(f->text, UILV_TEXT_MAX, 0u, value);
    f->tone = (uint8_t)tone;
}

void UiLvgl_Read(const UiLvgl *ui, const ui_state_t *st, unsigned signal, UiLvglFace *out)
{
    unsigned bit, count;
    if (out == NULL) return;
    out->text[0] = '\0';
    out->tone = UILV_TONE_PLAIN;
    if (st == NULL) return;
    switch (signal) {
    case UI_SIG_UI_MODE: {
        const unsigned m = st->mode < UILV_MODE_COUNT ? st->mode : 0u;
        uilv_say(out, st, uilv_mode_text[m], uilv_mode_tone[m]);
        break;
    }
    case UI_SIG_UI_BANNER: {
        const unsigned b = st->banner < UILV_BANNER_COUNT ? st->banner : 0u;
        uilv_say(out, st, uilv_banner_text[b], uilv_banner_tone[b]);
        break;
    }
    case UI_SIG_UI_LISTEN_ONLY:
        uilv_say_raw(out, st->listen_only ? "ON" : "OFF", st->listen_only ? UILV_TONE_WARN : UILV_TONE_PLAIN);
        break;
    case UI_SIG_UI_JOG_ARMED:
        if (ui_jog_armed(st)) {
            uilv_say(out, st, UI_T_ACTION_JOG_ARMED, UILV_TONE_WARN);
        } else {
            uilv_say(out, st, UI_T_ACTION_JOG_NOT_ARMED, UILV_TONE_MUTED);
        }
        break;
    case UI_SIG_UI_JOG_ARM_LEFT_S:
        uilv_say_num(out, (ui_jog_armed(st) && st->jog_armed_until > st->now) ? (st->jog_armed_until - st->now + 999u) / 1000u : 0u, UILV_TONE_PLAIN);
        break;
    case UI_SIG_UI_ALARM_COUNT:
        count = 0u;
        for (bit = 0u; bit < UILV_ALARM_COUNT; bit++) {
            if ((st->alarms & (1u << bit)) != 0u) count++;
        }
        uilv_say_num(out, count, count != 0u ? UILV_TONE_DANGER : UILV_TONE_OK);
        break;
    case UI_SIG_UI_LANGUAGE:
        uilv_say(out, st, UI_T_SETTINGS_LANGUAGE_NAME, UILV_TONE_PLAIN);
        break;
    case UI_SIG_UI_LOCKED:
        if (st->cfg.operator_pin_enabled == 0u) {
            uilv_say(out, st, UI_T_LOCK_STATE_OFF, UILV_TONE_MUTED);
        } else if (ui_locked(st)) {
            uilv_say(out, st, UI_T_LOCK_STATE_LOCKED, UILV_TONE_DANGER);
        } else {
            uilv_say(out, st, UI_T_LOCK_STATE_OPEN, UILV_TONE_OK);
        }
        break;
    case UI_SIG_ESTOP_LATCHED:
        if (st->latched != 0u || st->stop_pending != 0u) {
            uilv_say(out, st, UI_T_STOP_LATCHED, UILV_TONE_DANGER);
        } else {
            uilv_say(out, st, UI_T_LINK_OK, UILV_TONE_OK);
        }
        break;
    case UI_SIG_STACK_CAN_STATE:
        if (st->bus == UI_BUS_OK) {
            uilv_say(out, st, UI_T_LINK_OK, UILV_TONE_OK);
        } else if (st->bus == UI_BUS_WARN) {
            uilv_say(out, st, UI_T_LINK_BUS_WARN, UILV_TONE_WARN);
        } else {
            uilv_say(out, st, UI_T_LINK_BUS_OFF, UILV_TONE_DANGER);
        }
        break;
    case UI_SIG_STACK_CAN_TX_ERRORS:
        uilv_say_num(out, st->can_tx, st->can_tx >= st->cfg.can_warn_errors ? UILV_TONE_WARN : UILV_TONE_PLAIN);
        break;
    case UI_SIG_STACK_CAN_RX_ERRORS:
        uilv_say_num(out, st->can_rx, st->can_rx >= st->cfg.can_warn_errors ? UILV_TONE_WARN : UILV_TONE_PLAIN);
        break;
    case UI_SIG_ROBOT_MOVING:
        uilv_say_raw(out, st->moving != 0u ? "1" : "0", st->moving != 0u ? UILV_TONE_WARN : UILV_TONE_PLAIN);
        break;
    case UI_SIG_JETSON_LINK:
        if (st->link == UI_LINK_STARTING) {
            uilv_say(out, st, UI_T_LINK_STARTING, UILV_TONE_WARN);
        } else if (st->link == UI_LINK_OK) {
            uilv_say(out, st, UI_T_LINK_OK, UILV_TONE_OK);
        } else if (st->link == UI_LINK_SILENT) {
            uilv_say(out, st, UI_T_LINK_SILENT, UILV_TONE_DANGER);
        } else {
            uilv_say(out, st, UI_T_LINK_SPI_FAULT, UILV_TONE_DANGER);
        }
        break;
    case UI_SIG_JETSON_AGE_MS:
        if (st->seen_heartbeat != 0u) {
            uilv_say_num(out, st->now > st->last_heartbeat ? st->now - st->last_heartbeat : 0u, UILV_TONE_PLAIN);
        } else {
            uilv_say_raw(out, "--", UILV_TONE_PLAIN);
        }
        break;
    case UI_SIG_JETSON_SPI_ERRORS:
        uilv_say_num(out, st->spi_errors, UILV_TONE_PLAIN);
        break;
    case UI_SIG_JETSON_SAFETY_LEVEL:
        if (st->link != UI_LINK_OK) {
            uilv_say(out, st, UI_T_SYS_NOT_CONFIRMED, UILV_TONE_MUTED);
        } else {
            const unsigned z = st->zone_level < UILV_ZONE_COUNT ? st->zone_level : UI_ZONE_UNKNOWN;
            uilv_say(out, st, uilv_zone_text[z], z == 0u ? UILV_TONE_OK : (z == 1u || z == 3u) ? UILV_TONE_WARN : UILV_TONE_DANGER);
        }
        break;
    default:
        /* a reading the board gives: the Jetson's are "--" and muted while the Jetson is away */
        if (signal < UI_SIG_COUNT) {
            if (ui_signals[signal].needs_jetson != 0u && st->link != UI_LINK_OK) {
                uilv_say_raw(out, "--", UILV_TONE_MUTED);
            } else if (ui != NULL && ui->reading_set[signal] != 0u) {
                uilv_say_raw(out, ui->reading_text[signal], ui->reading_tone[signal]);
            }
        }
        break;
    }
}

/* the text of a value or a led: the reading, then its unit, or for the jog the seconds left */
static void uilv_value_text(const UiLvgl *ui, const ui_state_t *st, const UiLvglSpec *sp, const UiLvglFace *f, char *out)
{
    size_t n = uilv_put(out, UILV_TEXT_MAX, 0u, f->text);
    if (sp->value_signal != UI_NO_SIGNAL && sp->signal == UI_SIG_UI_JOG_ARMED) {
        UiLvglFace left;
        UiLvgl_Read(ui, st, sp->value_signal, &left);
        n = uilv_put(out, UILV_TEXT_MAX, n, "  ");
        n = uilv_put(out, UILV_TEXT_MAX, n, left.text);
        n = uilv_put(out, UILV_TEXT_MAX, n, " ");
        (void)uilv_put(out, UILV_TEXT_MAX, n, uilv_text(st, UI_T_UNIT_SECONDS));
    } else if (sp->unit != UI_NO_TEXT && strcmp(f->text, "--") != 0) {
        n = uilv_put(out, UILV_TEXT_MAX, n, " ");
        (void)uilv_put(out, UILV_TEXT_MAX, n, uilv_text(st, sp->unit));
    }
}

static void uilv_tone_colours(unsigned tone, uint32_t *fill, uint32_t *ink)
{
    switch (tone) {
    case UILV_TONE_OK: *fill = UILV_C_OK; *ink = UILV_C_OK_TEXT; break;
    case UILV_TONE_WARN: *fill = UILV_C_WARN; *ink = UILV_C_WARN_TEXT; break;
    case UILV_TONE_DANGER: *fill = UILV_C_DANGER; *ink = UILV_C_DANGER_TEXT; break;
    case UILV_TONE_MUTED: *fill = UILV_C_DISABLED; *ink = UILV_C_DISABLED_TEXT; break;
    default: *fill = UILV_C_SURFACE; *ink = UILV_C_TEXT; break;
    }
}

/* ---- the objects ---- */
static void uilv_hide(lv_obj_t *obj, int hide)
{
    if (obj == NULL) return;
    if (hide != 0) {
        lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_remove_flag(obj, LV_OBJ_FLAG_HIDDEN);
    }
}

static lv_obj_t *uilv_box(lv_obj_t *parent, const UiLvglSpec *sp, unsigned radius, unsigned border, uint32_t border_rgb, int transparent)
{
    lv_obj_t *box = lv_obj_create(parent);
    if (box == NULL) return NULL;
    lv_obj_remove_flag(box, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_pos(box, sp->x, sp->y);
    lv_obj_set_size(box, sp->w, sp->h);
    lv_obj_set_style_pad_all(box, 0, 0);
    lv_obj_set_style_radius(box, (int32_t)radius, 0);
    lv_obj_set_style_border_width(box, (int32_t)border, 0);
    lv_obj_set_style_border_color(box, lv_color_hex(border_rgb), 0);
    lv_obj_set_style_bg_color(box, lv_color_hex(UILV_C_SURFACE), 0);
    lv_obj_set_style_bg_opa(box, transparent != 0 ? LV_OPA_TRANSP : LV_OPA_COVER, 0);
    return box;
}

static lv_obj_t *uilv_label(const UiLvgl *ui, lv_obj_t *parent, unsigned font, int width, int centre, lv_align_t align, int x_ofs, int y_ofs)
{
    lv_obj_t *label = lv_label_create(parent);
    if (label == NULL) return NULL;
    lv_obj_remove_flag(label, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_width(label, width > 0 ? width : 1);
    if (font < UILV_FONT_COUNT && ui->ports.fonts[font] != NULL) lv_obj_set_style_text_font(label, ui->ports.fonts[font], 0);
    lv_obj_set_style_text_align(label, centre != 0 ? LV_TEXT_ALIGN_CENTER : LV_TEXT_ALIGN_LEFT, 0);
    lv_obj_align(label, align, x_ofs, y_ofs);
    return label;
}

static void uilv_event(lv_event_t *e)
{
    UiLvglWidget *w = (UiLvglWidget *)lv_event_get_user_data(e);
    const lv_event_code_t code = lv_event_get_code(e);
    if (w == NULL || w->ui == NULL || w->ui->ports.touch == NULL) return;
    if (code == LV_EVENT_PRESSED) {
        w->ui->ports.touch(w->ui->ports.ctx, w->spec.action, 1);
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        w->ui->ports.touch(w->ui->ports.ctx, w->spec.action, 0);
    }
}

int UiLvgl_Container(UiLvgl *ui, unsigned screen)
{
    lv_obj_t *box;
    if (ui == NULL || ui->root == NULL || screen >= UI_SCREEN_TABLE_COUNT) return UILV_E_ARG;
    box = lv_obj_create(ui->root);
    if (box == NULL) return UILV_E_CREATE;
    lv_obj_remove_flag(box, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(box, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_pos(box, 0, 0);
    lv_obj_set_size(box, UI_FRAME_WIDTH, UI_FRAME_HEIGHT);
    lv_obj_set_style_pad_all(box, 0, 0);
    lv_obj_set_style_radius(box, 0, 0);
    lv_obj_set_style_border_width(box, 0, 0);
    lv_obj_set_style_bg_opa(box, LV_OPA_TRANSP, 0);
    lv_obj_add_flag(box, LV_OBJ_FLAG_HIDDEN);
    ui->screen_box[screen] = box;
    return UILV_OK;
}

/* the caption and the value of a value or a led, one line when the box is short */
static int uilv_make_value(UiLvgl *ui, UiLvglWidget *w)
{
    const UiLvglSpec *sp = &w->spec;
    if (sp->h < UILV_SMALL_BOX) {
        w->text = uilv_label(ui, w->box, UILV_FONT_LABEL, (int)sp->w - 2 * UILV_TEXT_PAD, 0, LV_ALIGN_LEFT_MID, UILV_TEXT_PAD, 0);
        return w->text != NULL ? UILV_OK : UILV_E_CREATE;
    }
    w->cap = uilv_label(ui, w->box, UILV_FONT_LABEL, (int)sp->w - 2 * UILV_CAPTION_PAD, 0, LV_ALIGN_LEFT_MID, UILV_CAPTION_PAD, -(int)(sp->h * 3u / 10u));
    w->text = uilv_label(ui, w->box, UILV_FONT_VALUE, (int)sp->w - 2 * UILV_VALUE_PAD, 0, LV_ALIGN_LEFT_MID, UILV_VALUE_PAD, (int)(sp->h / 5u));
    return (w->cap != NULL && w->text != NULL) ? UILV_OK : UILV_E_CREATE;
}

static int uilv_make_button(UiLvgl *ui, UiLvglWidget *w)
{
    const UiLvglSpec *sp = &w->spec;
    const unsigned font = sp->action == UI_ACTID_STOP ? UILV_FONT_STOP : UILV_FONT_BUTTON;
    if ((sp->flags & UI_WF_HOLD) != 0u) {
        w->text = uilv_label(ui, w->box, font, (int)sp->w - 2 * UILV_TEXT_PAD, 1, LV_ALIGN_CENTER, 0, -(int)(sp->h / 6u));
        w->cap = uilv_label(ui, w->box, UILV_FONT_LABEL, (int)sp->w - 2 * UILV_HINT_PAD, 1, LV_ALIGN_CENTER, 0, (int)(sp->h / 3u));
        return (w->text != NULL && w->cap != NULL) ? UILV_OK : UILV_E_CREATE;
    }
    w->text = uilv_label(ui, w->box, font, (int)sp->w - 2 * UILV_TEXT_PAD, 1, LV_ALIGN_CENTER, 0, 0);
    return w->text != NULL ? UILV_OK : UILV_E_CREATE;
}

static int uilv_make_tab(UiLvgl *ui, UiLvglWidget *w)
{
    const UiLvglSpec *sp = &w->spec;
    w->text = uilv_label(ui, w->box, UILV_FONT_TAB, (int)sp->w - 2 * UILV_TEXT_PAD, 1, LV_ALIGN_CENTER, 0, 0);
    w->mark = lv_obj_create(w->box);
    if (w->text == NULL || w->mark == NULL) return UILV_E_CREATE;
    lv_obj_remove_flag(w->mark, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(w->mark, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_pos(w->mark, 0, (int32_t)sp->h - UILV_TAB_BAR);
    lv_obj_set_size(w->mark, sp->w, UILV_TAB_BAR);
    lv_obj_set_style_pad_all(w->mark, 0, 0);
    lv_obj_set_style_radius(w->mark, 0, 0);
    lv_obj_set_style_border_width(w->mark, 0, 0);
    lv_obj_set_style_bg_color(w->mark, lv_color_hex(UILV_C_WARN), 0);
    lv_obj_set_style_bg_opa(w->mark, LV_OPA_COVER, 0);
    lv_obj_add_flag(w->mark, LV_OBJ_FLAG_HIDDEN);
    return UILV_OK;
}

static int uilv_make_toggle(UiLvgl *ui, UiLvglWidget *w)
{
    const UiLvglSpec *sp = &w->spec;
    const int room = (int)sp->w - 230 - 2 * UILV_TOGGLE_PAD;
    w->text = uilv_label(ui, w->box, UILV_FONT_BUTTON, room, 0, LV_ALIGN_LEFT_MID, UILV_TOGGLE_PAD, -(int)(sp->h / 6u));
    w->cap = uilv_label(ui, w->box, UILV_FONT_LABEL, room, 0, LV_ALIGN_LEFT_MID, UILV_TOGGLE_PAD, (int)(sp->h / 3u));
    w->mark = lv_obj_create(w->box);
    if (w->text == NULL || w->cap == NULL || w->mark == NULL) return UILV_E_CREATE;
    lv_obj_remove_flag(w->mark, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(w->mark, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(w->mark, 110, 44);
    lv_obj_align(w->mark, LV_ALIGN_RIGHT_MID, -20, 0);
    lv_obj_set_style_pad_all(w->mark, 0, 0);
    lv_obj_set_style_radius(w->mark, 22, 0);
    lv_obj_set_style_border_width(w->mark, 0, 0);
    lv_obj_set_style_bg_color(w->mark, lv_color_hex(UILV_C_DISABLED), 0);
    lv_obj_set_style_bg_opa(w->mark, LV_OPA_COVER, 0);
    w->mark_text = uilv_label(ui, w->mark, UILV_FONT_LABEL, 100, 1, LV_ALIGN_CENTER, 0, 0);
    return w->mark_text != NULL ? UILV_OK : UILV_E_CREATE;
}

static int uilv_make_list(UiLvgl *ui, UiLvglWidget *w)
{
    const UiLvglSpec *sp = &w->spec;
    unsigned r;
    w->text = uilv_label(ui, w->box, UILV_FONT_VALUE, (int)sp->w - 2 * UILV_TEXT_PAD, 1, LV_ALIGN_CENTER, 0, 0);
    if (w->text == NULL) return UILV_E_CREATE;
    for (r = 0u; r < UILV_ALARM_ROWS; r++) {
        const UiLvglSpec row = {UILV_ALARM_ROW_INSET, (uint16_t)(UILV_ALARM_ROW_INSET + r * UILV_ALARM_ROW_STEP), (uint16_t)(sp->w - 2u * UILV_ALARM_ROW_INSET),
                                UILV_ALARM_ROW_HEIGHT, UI_NO_TEXT, UI_NO_TEXT, UI_NO_TEXT, UI_NO_SIGNAL, UI_NO_SIGNAL, UI_NO_ACTION_ID, 0, UILV_TM_NONE, UILV_GLOBAL};
        ui->alarm_box[r] = uilv_box(w->box, &row, UILV_ALARM_ROW_RADIUS, 0u, UILV_C_SURFACE, 0);
        if (ui->alarm_box[r] == NULL) return UILV_E_CREATE;
        lv_obj_remove_flag(ui->alarm_box[r], LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_flag(ui->alarm_box[r], LV_OBJ_FLAG_HIDDEN);
        ui->alarm_text[r] = uilv_label(ui, ui->alarm_box[r], UILV_FONT_BUTTON, (int)row.w - 2 * UILV_VALUE_PAD, 0, LV_ALIGN_LEFT_MID, UILV_VALUE_PAD, 0);
        if (ui->alarm_text[r] == NULL) return UILV_E_CREATE;
    }
    return UILV_OK;
}

static int uilv_make_image(UiLvgl *ui, UiLvglWidget *w)
{
    w->text = uilv_label(ui, w->box, UILV_FONT_LABEL, (int)w->spec.w - 2 * UILV_VALUE_PAD, 0, LV_ALIGN_TOP_LEFT, UILV_VALUE_PAD, 4);
    w->mark = lv_image_create(w->box);
    if (w->text == NULL || w->mark == NULL) return UILV_E_CREATE;
    lv_obj_remove_flag(w->mark, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_align(w->mark, LV_ALIGN_CENTER, 0, 0);
    lv_obj_add_flag(w->mark, LV_OBJ_FLAG_HIDDEN);
    ui->image_obj = w->mark;
    return UILV_OK;
}

int UiLvgl_Make(UiLvgl *ui, unsigned slot, lv_obj_t *parent, unsigned kind, const UiLvglSpec *sp)
{
    UiLvglWidget *w;
    const int stop = kind == UI_WK_BUTTON && sp != NULL && sp->action == UI_ACTID_STOP;
    unsigned radius;
    int rc;
    if (ui == NULL || sp == NULL || parent == NULL || slot >= UI_WIDGET_TOTAL) return UILV_E_ARG;
    w = &ui->w[slot];
    memset(w, 0, sizeof *w);
    w->ui = ui;
    w->kind = (uint8_t)kind;
    w->spec = *sp;
    if (slot + 1u > ui->count) ui->count = (uint16_t)(slot + 1u);
    radius = kind == UI_WK_BUTTON ? UILV_BUTTON_RADIUS : kind == UI_WK_BANNER ? UILV_BANNER_RADIUS : UILV_BOX_RADIUS;
    w->box = uilv_box(parent, sp, radius, kind == UI_WK_TEXT ? 0u : stop ? UILV_STOP_BORDER : UILV_BORDER, stop ? UILV_C_STOP_TEXT : UILV_C_TEXT_MUTED, kind == UI_WK_TEXT);
    if (w->box == NULL) return UILV_E_CREATE;
    switch (kind) {
    case UI_WK_VALUE:
    case UI_WK_LED: rc = uilv_make_value(ui, w); break;
    case UI_WK_BUTTON: rc = uilv_make_button(ui, w); break;
    case UI_WK_TOGGLE: rc = uilv_make_toggle(ui, w); break;
    case UI_WK_BANNER:
        w->text = uilv_label(ui, w->box, UILV_FONT_BANNER, (int)sp->w - 2 * UILV_BANNER_PAD, 0, LV_ALIGN_LEFT_MID, UILV_BANNER_PAD, 0);
        rc = w->text != NULL ? UILV_OK : UILV_E_CREATE;
        break;
    case UI_WK_TAB: rc = uilv_make_tab(ui, w); break;
    case UI_WK_LIST: rc = uilv_make_list(ui, w); break;
    case UI_WK_IMAGE: rc = uilv_make_image(ui, w); break;
    case UI_WK_TEXT:
        w->text = uilv_label(ui, w->box, UILV_FONT_NOTE, (int)sp->w - 2 * UILV_NOTE_PAD, 0, LV_ALIGN_LEFT_MID, UILV_NOTE_PAD, 0);
        rc = w->text != NULL ? UILV_OK : UILV_E_CREATE;
        break;
    default: rc = UILV_E_ARG; break;
    }
    if (rc != UILV_OK) return rc;
    if (sp->action != UI_NO_ACTION_ID) {
        (void)lv_obj_add_event_cb(w->box, uilv_event, LV_EVENT_ALL, w);
    } else {
        lv_obj_remove_flag(w->box, LV_OBJ_FLAG_CLICKABLE);
    }
    return UILV_OK;
}

int UiLvgl_Build(UiLvgl *ui, const UiLvglPorts *ports)
{
    if (ui == NULL || ports == NULL) return UILV_E_ARG;
    memset(ui, 0, sizeof *ui);
    ui->ports = *ports;
    ui->shown = 255u;
    ui->root = lv_obj_create(NULL);
    if (ui->root == NULL) return UILV_E_CREATE;
    lv_obj_remove_flag(ui->root, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_pad_all(ui->root, 0, 0);
    lv_obj_set_style_bg_color(ui->root, lv_color_hex(UILV_C_BACKGROUND), 0);
    lv_obj_set_style_bg_opa(ui->root, LV_OPA_COVER, 0);
    if (UiLvgl_BuildScreens(ui) != UILV_OK || ui->count != UI_WIDGET_TOTAL) return UILV_E_CREATE;
    lv_screen_load(ui->root);
    ui->ready = 1u;
    return UILV_OK;
}

/* ---- what changed ---- */
static uint32_t uilv_fnv(uint32_t h, const char *text)
{
    while (*text != '\0') {
        h ^= (uint8_t)*text++;
        h *= 16777619u;
    }
    h ^= 0xFFu;
    return h * 16777619u;
}

static uint32_t uilv_mix(uint32_t h, uint32_t value)
{
    unsigned i;
    for (i = 0u; i < 4u; i++) {
        h ^= (value >> (8u * i)) & 0xFFu;
        h *= 16777619u;
    }
    return h;
}

static void uilv_commit(UiLvglWidget *w, const UiLvglLook *k)
{
    uint32_t h = 2166136261u;
    h = uilv_fnv(h, k->text);
    h = uilv_fnv(h, k->cap);
    h = uilv_fnv(h, k->aux);
    h = uilv_mix(h, k->fill);
    h = uilv_mix(h, k->ink);
    h = uilv_mix(h, k->cap_ink);
    h = uilv_mix(h, k->mark_fill);
    h = uilv_mix(h, k->flag);
    if (w->painted != 0u && w->hash == h) return;
    w->painted = 1u;
    w->hash = h;
    lv_obj_set_style_bg_color(w->box, lv_color_hex(k->fill), 0);
    if (w->text != NULL) {
        lv_label_set_text(w->text, k->text);
        lv_obj_set_style_text_color(w->text, lv_color_hex(k->ink), 0);
    }
    if (w->cap != NULL) {
        lv_label_set_text(w->cap, k->cap);
        lv_obj_set_style_text_color(w->cap, lv_color_hex(k->cap_ink), 0);
    }
    if (w->kind == UI_WK_BUTTON) {
        uilv_hide(w->cap, k->flag == 0u);
    } else if (w->kind == UI_WK_TAB) {
        uilv_hide(w->mark, k->flag == 0u);
    } else if (w->kind == UI_WK_TOGGLE && w->mark != NULL && w->mark_text != NULL) {
        lv_label_set_text(w->mark_text, k->aux);
        lv_obj_set_style_text_color(w->mark_text, lv_color_hex(UILV_C_TEXT), 0);
        lv_obj_set_style_bg_color(w->mark, lv_color_hex(k->mark_fill), 0);
    }
}

static void uilv_apply_list(UiLvgl *ui, const ui_state_t *st, UiLvglWidget *w)
{
    UiLvglLook k;
    unsigned level, alarm, row = 0u;
    memset(&k, 0, sizeof k);
    (void)uilv_put(k.text, UILV_TEXT_MAX, 0u, uilv_text(st, w->spec.label));
    k.fill = UILV_C_SURFACE;
    k.ink = UILV_C_TEXT_MUTED;
    uilv_commit(w, &k);
    /* the most urgent first, the earlier alarm first among equals */
    for (level = 3u; level >= 1u && row < UILV_ALARM_ROWS; level--) {
        for (alarm = 0u; alarm < UILV_ALARM_COUNT && row < UILV_ALARM_ROWS; alarm++) {
            char line[UILV_TEXT_MAX];
            uint32_t fill, ink, h;
            size_t n;
            if (uilv_alarm_level[alarm] != level || (st->alarms & (1u << alarm)) == 0u) continue;
            n = uilv_put(line, sizeof line, 0u, level == 1u ? "!" : level == 2u ? "!!" : "X");
            n = uilv_put(line, sizeof line, n, "  ");
            n = uilv_put(line, sizeof line, n, uilv_text(st, uilv_alarm_text[alarm]));
            if ((st->acked & (1u << alarm)) != 0u) (void)uilv_put(line, sizeof line, n, "  (OK)");
            uilv_tone_colours(uilv_alarm_tone[alarm], &fill, &ink);
            h = uilv_mix(uilv_mix(uilv_fnv(2166136261u, line), fill), ink);
            if (ui->alarm_painted[row] == 0u || ui->alarm_hash[row] != h) {
                ui->alarm_painted[row] = 1u;
                ui->alarm_hash[row] = h;
                lv_obj_set_style_bg_color(ui->alarm_box[row], lv_color_hex(fill), 0);
                lv_label_set_text(ui->alarm_text[row], line);
                lv_obj_set_style_text_color(ui->alarm_text[row], lv_color_hex(ink), 0);
            }
            uilv_hide(ui->alarm_box[row], 0);
            row++;
        }
    }
    uilv_hide(w->text, row != 0u);
    for (alarm = row; alarm < UILV_ALARM_ROWS; alarm++) {
        ui->alarm_painted[alarm] = 0u;
        uilv_hide(ui->alarm_box[alarm], 1);
    }
}

static void uilv_apply_image(UiLvgl *ui, const ui_state_t *st, UiLvglWidget *w)
{
    UiLvglLook k;
    const int answering = st->link == UI_LINK_OK;
    memset(&k, 0, sizeof k);
    (void)uilv_put(k.text, UILV_TEXT_MAX, 0u, uilv_text(st, w->spec.label));
    k.fill = UILV_C_DISABLED;
    k.ink = UILV_C_TEXT;
    uilv_commit(w, &k);
    uilv_hide(w->text, answering == 0);
    uilv_hide(w->mark, answering == 0 || ui->image_src == NULL);
}

static void uilv_apply_widget(UiLvgl *ui, const ui_state_t *st, UiLvglWidget *w)
{
    const UiLvglSpec *sp = &w->spec;
    UiLvglLook k;
    UiLvglFace f;
    const char *label = uilv_text(st, sp->label);
    unsigned tone;
    size_t n;
    memset(&k, 0, sizeof k);
    switch (w->kind) {
    case UI_WK_VALUE:
    case UI_WK_LED:
        UiLvgl_Read(ui, st, sp->signal, &f);
        uilv_value_text(ui, st, sp, &f, k.cap); /* the value waits in the caption until it is known where it goes */
        tone = (sp->tone_mode == UILV_TM_ANY || (sp->tone_mode == UILV_TM_ALERT && (f.tone == UILV_TONE_OK || f.tone == UILV_TONE_WARN || f.tone == UILV_TONE_DANGER)))
                   ? f.tone : (unsigned)UILV_TONE_PLAIN;
        uilv_tone_colours(tone, &k.fill, &k.ink);
        k.cap_ink = k.ink;
        if (sp->h < UILV_SMALL_BOX) {
            n = uilv_put(k.text, UILV_TEXT_MAX, 0u, label);
            n = uilv_put(k.text, UILV_TEXT_MAX, n, ": ");
            (void)uilv_put(k.text, UILV_TEXT_MAX, n, k.cap);
            k.cap[0] = '\0';
        } else {
            (void)uilv_put(k.text, UILV_TEXT_MAX, 0u, k.cap);
            (void)uilv_put(k.cap, UILV_TEXT_MAX, 0u, label);
        }
        break;
    case UI_WK_BANNER:
        UiLvgl_Read(ui, st, sp->signal, &f);
        (void)uilv_put(k.text, UILV_TEXT_MAX, 0u, f.text);
        uilv_tone_colours(f.tone, &k.fill, &k.ink);
        break;
    case UI_WK_BUTTON: {
        const int enabled = sp->action >= UI_ACT_COUNT || ui_refusal(st, sp->action) < 0;
        const int stop = sp->action == UI_ACTID_STOP;
        (void)uilv_put(k.text, UILV_TEXT_MAX, 0u, label);
        (void)uilv_put(k.cap, UILV_TEXT_MAX, 0u, uilv_text(st, UI_T_HINT_HOLD_TO_CONFIRM));
        k.fill = stop ? UILV_C_STOP : enabled ? UILV_C_SURFACE : UILV_C_DISABLED;
        k.ink = stop ? UILV_C_STOP_TEXT : enabled ? UILV_C_TEXT : UILV_C_DISABLED_TEXT;
        k.cap_ink = k.ink;
        k.flag = (uint8_t)enabled;
        break;
    }
    case UI_WK_TAB: {
        const int selected = sp->action >= UI_ACTID_NAV_DASHBOARD && (unsigned)(sp->action - UI_ACTID_NAV_DASHBOARD) == st->screen;
        (void)uilv_put(k.text, UILV_TEXT_MAX, 0u, label);
        k.fill = selected ? UILV_C_SURFACE : UILV_C_BACKGROUND;
        k.ink = selected ? UILV_C_TEXT : UILV_C_TEXT_MUTED;
        k.flag = (uint8_t)selected;
        break;
    }
    case UI_WK_TOGGLE:
        UiLvgl_Read(ui, st, sp->signal, &f);
        (void)uilv_put(k.aux, UILV_READING_MAX, 0u, f.text);
        (void)uilv_put(k.text, UILV_TEXT_MAX, 0u, label);
        (void)uilv_put(k.cap, UILV_TEXT_MAX, 0u, uilv_text(st, sp->hint));
        k.fill = UILV_C_SURFACE;
        k.ink = UILV_C_TEXT;
        k.cap_ink = UILV_C_TEXT_MUTED;
        k.mark_fill = strcmp(f.text, "ON") == 0 ? UILV_C_WARN : UILV_C_DISABLED;
        break;
    case UI_WK_TEXT:
        (void)uilv_put(k.text, UILV_TEXT_MAX, 0u, (sp->screen != UILV_GLOBAL && ui_screens[sp->screen].needs_jetson != 0u && st->link != UI_LINK_OK)
                                                      ? uilv_text(st, UI_T_CAM_NEEDS_JETSON) : label);
        k.fill = UILV_C_BACKGROUND;
        k.ink = UILV_C_TEXT;
        break;
    case UI_WK_LIST:
        uilv_apply_list(ui, st, w);
        return;
    case UI_WK_IMAGE:
        uilv_apply_image(ui, st, w);
        return;
    default:
        return;
    }
    uilv_commit(w, &k);
}

void UiLvgl_Apply(UiLvgl *ui, const ui_state_t *st)
{
    unsigned i, screen;
    if (ui == NULL || st == NULL || ui->ready == 0u) return;
    screen = st->screen < UI_SCREEN_TABLE_COUNT ? st->screen : 0u;
    if (ui->shown != screen) {
        for (i = 0u; i < UI_SCREEN_TABLE_COUNT; i++) uilv_hide(ui->screen_box[i], i != screen);
        ui->shown = (uint8_t)screen;
    }
    for (i = 0u; i < ui->count; i++) {
        UiLvglWidget *w = &ui->w[i];
        if (w->spec.screen == UILV_GLOBAL || w->spec.screen == screen) uilv_apply_widget(ui, st, w);
    }
}

void UiLvgl_SetReading(UiLvgl *ui, unsigned signal, const char *text, unsigned tone)
{
    if (ui == NULL || signal >= UI_SIG_COUNT) return;
    (void)uilv_put(ui->reading_text[signal], UILV_READING_MAX, 0u, text);
    ui->reading_tone[signal] = (uint8_t)(tone < UILV_TONE_COUNT ? tone : (unsigned)UILV_TONE_PLAIN);
    ui->reading_set[signal] = 1u;
}

void UiLvgl_SetImage(UiLvgl *ui, const void *src)
{
    if (ui == NULL) return;
    ui->image_src = src;
    if (src != NULL && ui->image_obj != NULL) lv_image_set_src(ui->image_obj, src);
}

#endif /* HYDRA_UI_LVGL_SCREENS */
