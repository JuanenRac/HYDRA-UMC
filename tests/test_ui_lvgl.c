/* =============================================================================
 * HYDRA-UMC Firmware - tests/test_ui_lvgl.c
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * Host test of the LVGL screens of the interface (src/ui_h757/core/ui_lvgl.c and the generated ui_lvgl_screens.c) against a double of the library
 * (tests/stubs/ui_screens_library/lvgl_double.h) that records every object the screens make and every call they make on it:
 *  - the objects: one per widget of src/ui_h757/spec/ui_spec.json with its rectangle, its place in the tree, its touch handler and its touch size, and a creation that fails at
 *    any step leaves the screens not ready and writes nothing;
 *  - what they say: every scene (normal, degraded, stopped, alarm, listen-only, locked) in English and in Japanese, text, fill and ink of every widget, against the faces
 *    tools/ui_faces.py wrote into src/ui_h757/test/ui_lvgl_vectors.h (the reference of tools/ui_render.py);
 *  - what they change: nothing is written again while nothing changed, the screen on show, the hint of a held button, the selected tab, the list of alarms (the most urgent
 *    first, at most the rows of config/ui_lvgl.cfg, acknowledged ones marked), the pill of the toggle, the picture of the camera, the readings, the fonts and the touch port.
 * Evidence: simulator.
 *
 *   cc -std=c11 -Wall -Wextra -DHYDRA_UI_LVGL_SCREENS=1 -DHYDRA_UI_LIBRARY_DOUBLE=1 -Itests/stubs/ui_screens_library -Isrc/ui_h757/core -Isrc/ui_h757/test -o test_ui_lvgl tests/test_ui_lvgl.c src/ui_h757/core/ui_lvgl.c src/ui_h757/core/ui_lvgl_screens.c src/ui_h757/core/ui_core.c
 */
#include <stdio.h>
#include <string.h>

#include "ui_config.h"
#include "ui_lvgl.h"
#include "ui_lvgl_vectors.h"

static int failures = 0;
#define CHECK(cond, msg) do { if (!(cond)) { if (failures < 40) printf("  FAIL: %s (line %d)\n", (msg), __LINE__); failures++; } } while (0)

/* ---- the library double ---- */
struct lv_obj_t {
    int kind; /* 1 object, 2 label, 3 image */
    lv_obj_t *parent;
    int32_t x, y, w, h;
    unsigned flags;
    uint32_t bg, ink;
    int bg_set, ink_set, opa;
    char text[400];
    const lv_font_t *font;
    lv_align_t align;
    int32_t align_x, align_y;
    lv_event_cb_t cb;
    void *user;
    const void *src;
};
struct lv_event_t {
    lv_event_code_t code;
    void *user;
};

#define POOL 2048u
static lv_obj_t pool[POOL];
static unsigned pool_used, create_calls, fail_at, label_sets;
static lv_obj_t *loaded;

static void pool_reset(void)
{
    memset(pool, 0, sizeof pool);
    pool_used = 0u;
    create_calls = 0u;
    label_sets = 0u;
    loaded = NULL;
}

static lv_obj_t *make(int kind, lv_obj_t *parent)
{
    lv_obj_t *o;
    create_calls++;
    if (fail_at != 0u && create_calls == fail_at) return NULL;
    if (pool_used >= POOL) return NULL;
    o = &pool[pool_used++];
    o->kind = kind;
    o->parent = parent;
    o->flags = kind == 1 ? (LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE) : 0u;
    return o;
}

lv_obj_t *lv_obj_create(lv_obj_t *parent) { return make(1, parent); }
lv_obj_t *lv_label_create(lv_obj_t *parent) { return make(2, parent); }
lv_obj_t *lv_image_create(lv_obj_t *parent) { return make(3, parent); }
void lv_screen_load(lv_obj_t *screen) { loaded = screen; }
void lv_obj_set_pos(lv_obj_t *o, int32_t x, int32_t y) { o->x = x; o->y = y; }
void lv_obj_set_size(lv_obj_t *o, int32_t w, int32_t h) { o->w = w; o->h = h; }
void lv_obj_set_width(lv_obj_t *o, int32_t w) { o->w = w; }
void lv_obj_align(lv_obj_t *o, lv_align_t a, int32_t x, int32_t y) { o->align = a; o->align_x = x; o->align_y = y; }
void lv_obj_set_hidden(lv_obj_t *o, bool en) { if (en) o->flags |= LV_OBJ_FLAG_HIDDEN; else o->flags &= ~(unsigned)LV_OBJ_FLAG_HIDDEN; }
void lv_obj_set_clickable(lv_obj_t *o, bool en) { if (en) o->flags |= LV_OBJ_FLAG_CLICKABLE; else o->flags &= ~(unsigned)LV_OBJ_FLAG_CLICKABLE; }
void lv_obj_set_scrollable(lv_obj_t *o, bool en) { if (en) o->flags |= LV_OBJ_FLAG_SCROLLABLE; else o->flags &= ~(unsigned)LV_OBJ_FLAG_SCROLLABLE; }
lv_event_dsc_t *lv_obj_add_event_cb(lv_obj_t *o, lv_event_cb_t cb, lv_event_code_t filter, void *user)
{
    (void)filter;
    o->cb = cb;
    o->user = user;
    return NULL;
}
lv_event_code_t lv_event_get_code(lv_event_t *e) { return e->code; }
void *lv_event_get_user_data(lv_event_t *e) { return e->user; }
void lv_obj_set_style_pad_all(lv_obj_t *o, int32_t v, lv_style_selector_t s) { (void)o; (void)v; (void)s; }
void lv_obj_set_style_radius(lv_obj_t *o, int32_t v, lv_style_selector_t s) { (void)o; (void)v; (void)s; }
void lv_obj_set_style_border_width(lv_obj_t *o, int32_t v, lv_style_selector_t s) { (void)o; (void)v; (void)s; }
void lv_obj_set_style_border_color(lv_obj_t *o, lv_color_t v, lv_style_selector_t s) { (void)o; (void)v; (void)s; }
void lv_obj_set_style_bg_color(lv_obj_t *o, lv_color_t v, lv_style_selector_t s) { (void)s; o->bg = v.rgb; o->bg_set = 1; }
void lv_obj_set_style_bg_opa(lv_obj_t *o, lv_opa_t v, lv_style_selector_t s) { (void)s; o->opa = v; }
void lv_obj_set_style_text_color(lv_obj_t *o, lv_color_t v, lv_style_selector_t s) { (void)s; o->ink = v.rgb; o->ink_set = 1; }
void lv_obj_set_style_text_font(lv_obj_t *o, const lv_font_t *v, lv_style_selector_t s) { (void)s; o->font = v; }
void lv_obj_set_style_text_align(lv_obj_t *o, lv_text_align_t v, lv_style_selector_t s) { (void)o; (void)v; (void)s; }
void lv_label_set_text(lv_obj_t *o, const char *t)
{
    strncpy(o->text, t, sizeof o->text - 1u);
    o->text[sizeof o->text - 1u] = '\0';
    label_sets++;
}
void lv_image_set_src(lv_obj_t *o, const void *src) { o->src = src; }

/* ---- helpers ---- */
static UiLvgl ui;
static UiLvglPorts ports;
static unsigned touches;
static int last_action, last_down;
static lv_font_t font_stop = {40}, font_button = {28};

static void touch_port(void *ctx, uint8_t action, int down)
{
    (void)ctx;
    touches++;
    last_action = action;
    last_down = down;
}

static void build_normal(void)
{
    memset(&ports, 0, sizeof ports);
    ports.touch = touch_port;
    ports.fonts[UILV_FONT_STOP] = &font_stop;
    ports.fonts[UILV_FONT_BUTTON] = &font_button;
    pool_reset();
    fail_at = 0u;
    touches = 0u;
    CHECK(UiLvgl_Build(&ui, &ports) == UILV_OK, "the screens are built");
}

static ui_event_kind_t kind_of(const char *name)
{
    static const struct { const char *name; ui_event_kind_t kind; } table[] = {
        {"TICK", UI_EV_TICK}, {"HB", UI_EV_HEARTBEAT}, {"SPI_ERR", UI_EV_SPI_ERROR}, {"SPI_OK", UI_EV_SPI_OK}, {"CAN", UI_EV_CAN}, {"ESTOP", UI_EV_ESTOP},
        {"MOTION", UI_EV_MOTION}, {"NAV", UI_EV_NAV}, {"DOWN", UI_EV_TOUCH_DOWN}, {"UP", UI_EV_TOUCH_UP},
    };
    unsigned i;
    for (i = 0u; i < sizeof table / sizeof table[0]; i++) {
        if (strcmp(table[i].name, name) == 0) return table[i].kind;
    }
    CHECK(0, "an event of the vectors is known");
    return UI_EV_TICK;
}

static void make_state(ui_state_t *st, unsigned scene)
{
    ui_config_t cfg = UI_CONFIG_DEFAULT;
    unsigned i;
    cfg.operator_pin_enabled = uilv_vec_scenes[scene].operator_pin;
    ui_init(st, &cfg);
    for (i = 0u; i < uilv_vec_scenes[scene].count; i++) {
        const uilv_vec_event_t *e = &uilv_vec_scenes[scene].events[i];
        (void)ui_event(st, e->t, kind_of(e->name), e->a, e->b, e->c);
    }
}

static void set_readings(void)
{
    unsigned i;
    for (i = 0u; i < UILV_VEC_READING_COUNT; i++) UiLvgl_SetReading(&ui, uilv_vec_readings[i].signal, uilv_vec_readings[i].text, UILV_TONE_PLAIN);
}

static int slot_of_kind(unsigned kind)
{
    unsigned i;
    for (i = 0u; i < ui.count; i++) {
        if (ui.w[i].kind == kind) return (int)i;
    }
    return -1;
}

static int slot_of_action(unsigned action)
{
    unsigned i;
    for (i = 0u; i < ui.count; i++) {
        if (ui.w[i].kind == UI_WK_BUTTON && ui.w[i].spec.action == action) return (int)i;
    }
    return -1;
}

/* ---- the objects ---- */
static void check_widget(unsigned slot, const ui_widget_t *def, const lv_obj_t *parent, unsigned screen)
{
    const UiLvglWidget *w = &ui.w[slot];
    CHECK(w->box != NULL && w->box->parent == parent, "a widget sits in its screen box (or the root for a global one)");
    CHECK(w->box->x == def->x && w->box->y == def->y && w->box->w == def->w && w->box->h == def->h, "the box has the rectangle of the spec");
    CHECK(w->kind == def->kind && w->spec.screen == screen, "the kind and the screen are the ones of the spec");
    CHECK(w->spec.signal == def->signal && w->spec.value_signal == def->value_signal && w->spec.action == def->action, "the signals and the action are the ones of the spec");
    CHECK(w->spec.label == def->label && w->spec.hint == def->hint && w->spec.unit == def->unit && w->spec.flags == def->flags, "the texts and the flags are the ones of the spec");
    CHECK(w->ui == &ui, "the record points back at the screens");
    if (def->action != UI_NO_ACTION_ID) {
        CHECK(w->box->cb != NULL && w->box->user == w && (w->box->flags & LV_OBJ_FLAG_CLICKABLE) != 0u, "a widget with an action takes touches");
        if (def->kind == UI_WK_BUTTON || def->kind == UI_WK_TAB) {
            CHECK(def->w >= UI_MIN_TOUCH_PX && def->h >= UI_MIN_TOUCH_PX, "a button and a tab are at least the touch size");
        }
    } else {
        CHECK(w->box->cb == NULL && (w->box->flags & LV_OBJ_FLAG_CLICKABLE) == 0u, "a widget with no action takes no touch");
    }
}

static void test_objects(void)
{
    unsigned s, i, slot = 0u;
    int stop;
    build_normal();
    CHECK(loaded == ui.root && ui.ready == 1u && ui.count == UI_WIDGET_TOTAL, "the root is loaded and every slot is made");
    CHECK(ui.root->parent == NULL, "the root is a screen of the library");
    for (i = 0u; i < UI_GLOBAL_WIDGET_COUNT; i++) check_widget(slot++, &ui_global_widgets[i], ui.root, UILV_GLOBAL);
    for (s = 0u; s < UI_SCREEN_TABLE_COUNT; s++) {
        CHECK(ui.screen_box[s] != NULL && ui.screen_box[s]->parent == ui.root && (ui.screen_box[s]->flags & LV_OBJ_FLAG_HIDDEN) != 0u, "a screen box is hidden until it is shown");
        CHECK((ui.screen_box[s]->flags & LV_OBJ_FLAG_CLICKABLE) == 0u && ui.screen_box[s]->w == UI_FRAME_WIDTH && ui.screen_box[s]->h == UI_FRAME_HEIGHT, "a screen box covers the frame and takes no touch");
        for (i = 0u; i < ui_screens[s].count; i++) check_widget(slot++, &ui_screens[s].widgets[i], ui.screen_box[s], s);
    }
    CHECK(slot == UI_WIDGET_TOTAL, "the table of the spec has as many widgets as the slots");
    stop = slot_of_action(UI_ACTID_STOP);
    CHECK(stop >= 0 && ui.w[stop].spec.screen == UILV_GLOBAL, "the STOP button is a global widget");
    CHECK(stop >= 0 && ui.w[stop].spec.w >= 240u && ui.w[stop].spec.h >= 88u, "the STOP button is at least the size of stop_min_px of the spec");
    CHECK(stop >= 0 && ui.w[stop].text->font == &font_stop, "the STOP caption takes the font of the STOP role");
    i = (unsigned)slot_of_action(UI_ACTID_JOG_ARM);
    CHECK(ui.w[i].text->font == &font_button, "another button takes the font of the button role");
    i = (unsigned)slot_of_kind(UI_WK_BANNER);
    CHECK(ui.w[i].text->font == NULL, "a role with no font leaves the default font of the library");
    for (i = 0u; i < UI_T_COUNT; i++) {
        for (s = 0u; s < UI_LANG_COUNT; s++) CHECK(2u * strlen(ui_texts[i][s]) + 40u <= UILV_TEXT_MAX, "the longest text and its caption fit the line buffer");
    }
}

static void test_creation_failures(void)
{
    unsigned n, k;
    ui_state_t st;
    ui_config_t cfg = UI_CONFIG_DEFAULT;
    ui_init(&st, &cfg);
    build_normal();
    n = create_calls;
    CHECK(n > UI_WIDGET_TOTAL, "a build makes more objects than widgets");
    for (k = 1u; k <= n; k++) {
        int rc;
        pool_reset();
        fail_at = k;
        rc = UiLvgl_Build(&ui, &ports);
        CHECK(rc == UILV_E_CREATE, "a creation that fails ends the build with an error");
        CHECK(ui.ready == 0u && loaded == NULL, "the screens are not ready and the library got no screen");
        UiLvgl_Apply(&ui, &st);
        CHECK(label_sets == 0u, "an Apply on screens that are not ready writes nothing");
    }
    fail_at = 0u;
    pool_reset();
    CHECK(UiLvgl_Build(NULL, &ports) == UILV_E_ARG && UiLvgl_Build(&ui, NULL) == UILV_E_ARG, "a build with no screens or no ports is refused");
    CHECK(create_calls == 0u, "a refused build makes nothing");
    memset(&ui, 0, sizeof ui);
    CHECK(UiLvgl_Container(&ui, 0u) == UILV_E_ARG && UiLvgl_Container(NULL, 0u) == UILV_E_ARG, "a screen box needs a root");
    build_normal();
    {
        const UiLvglSpec spec = {0, 0, 10, 10, UI_NO_TEXT, UI_NO_TEXT, UI_NO_TEXT, UI_NO_SIGNAL, UI_NO_SIGNAL, UI_NO_ACTION_ID, 0, UILV_TM_NONE, UILV_GLOBAL};
        CHECK(UiLvgl_Container(&ui, UI_SCREEN_TABLE_COUNT) == UILV_E_ARG, "a screen box of a screen that does not exist is refused");
        CHECK(UiLvgl_Make(&ui, UI_WIDGET_TOTAL, ui.root, UI_WK_VALUE, &spec) == UILV_E_ARG, "a slot past the end is refused");
        CHECK(UiLvgl_Make(&ui, 0u, NULL, UI_WK_VALUE, &spec) == UILV_E_ARG && UiLvgl_Make(&ui, 0u, ui.root, UI_WK_VALUE, NULL) == UILV_E_ARG, "no parent or no spec is refused");
        CHECK(UiLvgl_Make(NULL, 0u, ui.root, UI_WK_VALUE, &spec) == UILV_E_ARG, "no screens is refused");
        CHECK(UiLvgl_Make(&ui, 0u, ui.root, 99u, &spec) == UILV_E_ARG, "a kind that does not exist is refused");
    }
}

/* ---- what they say ---- */
static void test_vectors(void)
{
    unsigned r;
    ui_state_t st;
    build_normal();
    set_readings();
    for (r = 0u; r < UILV_VEC_ROW_COUNT; r++) {
        const uilv_vec_row_t *row = &uilv_vec_rows[r];
        const UiLvglWidget *w = &ui.w[row->widget];
        make_state(&st, row->scene);
        st.language = row->lang;
        st.screen = row->screen;
        UiLvgl_Apply(&ui, &st);
        if (strcmp(w->text->text, row->text) != 0) {
            if (failures < 40) printf("  row %u (scene %u, language %u, screen %u, widget %u): text \"%s\", expected \"%s\"\n", r, row->scene, row->lang, row->screen, row->widget, w->text->text, row->text);
            failures++;
        }
        if (row->fill != UILV_VEC_NO_FILL && w->box->bg != row->fill) {
            if (failures < 40) printf("  row %u (scene %u, widget %u): fill %06X, expected %06X\n", r, row->scene, row->widget, (unsigned)w->box->bg, (unsigned)row->fill);
            failures++;
        }
        if (w->text->ink != row->ink) {
            if (failures < 40) printf("  row %u (scene %u, widget %u): ink %06X, expected %06X\n", r, row->scene, row->widget, (unsigned)w->text->ink, (unsigned)row->ink);
            failures++;
        }
    }
}

/* ---- what they change ---- */
static void test_caching_and_screens(void)
{
    ui_state_t st;
    unsigned before, s, i;
    build_normal();
    set_readings();
    make_state(&st, 0u);
    UiLvgl_Apply(&ui, &st);
    before = label_sets;
    CHECK(before > 0u, "the first Apply writes the texts");
    UiLvgl_Apply(&ui, &st);
    CHECK(label_sets == before, "the same state writes nothing again");
    st.language = 5u;
    UiLvgl_Apply(&ui, &st);
    CHECK(label_sets > before, "another language is written");
    before = label_sets;
    st.language = 200u;
    UiLvgl_Apply(&ui, &st);
    st.language = 0u;
    UiLvgl_Apply(&ui, &st);
    CHECK(label_sets > before, "a language that does not exist reads as the first one");
    i = (unsigned)slot_of_kind(UI_WK_BANNER);
    st.language = 200u;
    UiLvgl_Apply(&ui, &st);
    CHECK(strcmp(ui.w[i].text->text, ui_texts[uilv_banner_text[st.banner]][0]) == 0, "the text of a language that does not exist is the English one");
    st.language = 0u;
    for (s = 0u; s < UI_SCREEN_TABLE_COUNT; s++) {
        unsigned k;
        st.screen = (uint8_t)s;
        UiLvgl_Apply(&ui, &st);
        for (k = 0u; k < UI_SCREEN_TABLE_COUNT; k++) CHECK(((ui.screen_box[k]->flags & LV_OBJ_FLAG_HIDDEN) == 0u) == (k == s), "only the screen on show is not hidden");
    }
    st.screen = 77u;
    UiLvgl_Apply(&ui, &st);
    CHECK((ui.screen_box[0]->flags & LV_OBJ_FLAG_HIDDEN) == 0u && ui.shown == 0u, "a screen that does not exist shows the first one");
    UiLvgl_Apply(NULL, &st);
    UiLvgl_Apply(&ui, NULL);
}

static void test_buttons_tabs_toggle(void)
{
    ui_state_t st;
    unsigned i;
    int release, found = 0;
    build_normal();
    set_readings();
    make_state(&st, 0u);
    st.screen = 1u; /* the control screen has the release button */
    release = slot_of_action(UI_ACTID_RELEASE);
    CHECK(release >= 0, "there is a release button");
    UiLvgl_Apply(&ui, &st);
    CHECK(ui.w[release].box->bg == UILV_C_DISABLED && (ui.w[release].cap->flags & LV_OBJ_FLAG_HIDDEN) != 0u, "a refused held button is grey and has no hint");
    for (i = 0u; i < UILV_VEC_SCENE_COUNT; i++) {
        make_state(&st, i);
        st.screen = 1u;
        UiLvgl_Apply(&ui, &st);
        if (ui_refusal(&st, UI_ACT_RELEASE) < 0) {
            found = 1;
            CHECK(ui.w[release].box->bg == UILV_C_SURFACE && (ui.w[release].cap->flags & LV_OBJ_FLAG_HIDDEN) == 0u, "an allowed held button shows its hint");
            CHECK(strcmp(ui.w[release].cap->text, ui_texts[UI_T_HINT_HOLD_TO_CONFIRM][0]) == 0, "the hint is the hold hint");
        }
    }
    CHECK(found == 1, "one of the scenes allows the release");
    /* the selected tab is the screen on show, and only that one has its bar */
    make_state(&st, 0u);
    for (i = 0u; i < UI_SCREEN_TABLE_COUNT; i++) {
        unsigned k, selected = 0u;
        st.screen = (uint8_t)i;
        UiLvgl_Apply(&ui, &st);
        for (k = 0u; k < ui.count; k++) {
            if (ui.w[k].kind != UI_WK_TAB) continue;
            if ((ui.w[k].mark->flags & LV_OBJ_FLAG_HIDDEN) == 0u) {
                selected++;
                CHECK((unsigned)(ui.w[k].spec.action - UI_ACTID_NAV_DASHBOARD) == i && ui.w[k].box->bg == UILV_C_SURFACE, "the tab with a bar is the screen on show");
            }
        }
        CHECK(selected == (i < 8u ? 1u : 0u), "one tab is selected, none while the unlock screen is on show");
    }
    /* the toggle shows its state in the pill */
    i = (unsigned)slot_of_kind(UI_WK_TOGGLE);
    st.screen = 7u;
    make_state(&st, 0u);
    st.screen = 7u;
    UiLvgl_Apply(&ui, &st);
    CHECK(strcmp(ui.w[i].mark_text->text, "OFF") == 0 && ui.w[i].mark->bg == UILV_C_DISABLED, "listen-only off: the pill reads OFF and is grey");
    make_state(&st, 4u);
    st.screen = 7u;
    UiLvgl_Apply(&ui, &st);
    CHECK(strcmp(ui.w[i].mark_text->text, "ON") == 0 && ui.w[i].mark->bg == UILV_C_WARN, "listen-only on: the pill reads ON and is amber");
    CHECK(strcmp(ui.w[i].cap->text, ui_texts[ui.w[i].spec.hint][0]) == 0, "the toggle shows its hint");
}

_Static_assert(UILV_ALARM_ROWS == 7, "the list test names the seven rows of config/ui_lvgl.cfg");

static void test_alarm_list(void)
{
    static const unsigned order[7] = {3u, 4u, 5u, 9u, 7u, 8u, 0u};
    ui_state_t st;
    unsigned r, list;
    char expect[UILV_TEXT_MAX];
    build_normal();
    set_readings();
    make_state(&st, 0u);
    list = (unsigned)slot_of_kind(UI_WK_LIST);
    st.screen = 6u;
    st.alarms = 0x3FFu;
    st.acked = (uint16_t)((1u << 9) | (1u << 0));
    UiLvgl_Apply(&ui, &st);
    CHECK((ui.w[list].text->flags & LV_OBJ_FLAG_HIDDEN) != 0u, "the empty message is hidden while there are alarms");
    for (r = 0u; r < UILV_ALARM_ROWS; r++) {
        const unsigned n = order[r];
        const unsigned level = uilv_alarm_level[n];
        snprintf(expect, sizeof expect, "%s  %s%s", level == 1u ? "!" : level == 2u ? "!!" : "X", ui_texts[uilv_alarm_text[n]][0], (n == 9u || n == 0u) ? "  (OK)" : "");
        CHECK((ui.alarm_box[r]->flags & LV_OBJ_FLAG_HIDDEN) == 0u, "a row with an alarm is shown");
        CHECK(strcmp(ui.alarm_text[r]->text, expect) == 0, "the rows run from the most urgent, the earlier first among equals, acknowledged ones marked");
        CHECK(ui.alarm_box[r]->bg == (level == 1u ? UILV_C_WARN : UILV_C_DANGER), "a warning row is amber and a danger or fault row is red");
    }
    {
        const unsigned painted = label_sets;
        UiLvgl_Apply(&ui, &st);
        CHECK(label_sets == painted, "the same alarms write nothing again");
    }
    st.alarms = (uint16_t)(1u << 3);
    UiLvgl_Apply(&ui, &st);
    CHECK((ui.alarm_box[0]->flags & LV_OBJ_FLAG_HIDDEN) == 0u && (ui.alarm_box[1]->flags & LV_OBJ_FLAG_HIDDEN) != 0u, "a row with no alarm is hidden");
    CHECK(strncmp(ui.alarm_text[0]->text, "X  ", 3) == 0, "a fault is tagged X");
    st.alarms = 0u;
    UiLvgl_Apply(&ui, &st);
    CHECK((ui.w[list].text->flags & LV_OBJ_FLAG_HIDDEN) == 0u && (ui.alarm_box[0]->flags & LV_OBJ_FLAG_HIDDEN) != 0u, "with no alarms the message shows and every row is hidden");
    st.alarms = (uint16_t)(1u << 3);
    UiLvgl_Apply(&ui, &st);
    CHECK(strncmp(ui.alarm_text[0]->text, "X  ", 3) == 0, "a row that was hidden is written again when it comes back");
}

static void test_camera_and_readings(void)
{
    ui_state_t st;
    unsigned img;
    int marker = 0;
    UiLvglFace face;
    char longest[64];
    build_normal();
    set_readings();
    make_state(&st, 0u);
    img = (unsigned)slot_of_kind(UI_WK_IMAGE);
    st.screen = 2u;
    UiLvgl_Apply(&ui, &st);
    CHECK((ui.w[img].text->flags & LV_OBJ_FLAG_HIDDEN) == 0u && (ui.w[img].mark->flags & LV_OBJ_FLAG_HIDDEN) != 0u, "with the Jetson answering and no picture the caption shows and the picture does not");
    UiLvgl_SetImage(&ui, &marker);
    CHECK(ui.w[img].mark->src == &marker, "the picture is given to the library");
    UiLvgl_Apply(&ui, &st);
    CHECK((ui.w[img].mark->flags & LV_OBJ_FLAG_HIDDEN) == 0u, "with a picture the picture shows");
    st.link = UI_LINK_SILENT;
    UiLvgl_Apply(&ui, &st);
    CHECK((ui.w[img].mark->flags & LV_OBJ_FLAG_HIDDEN) != 0u && (ui.w[img].text->flags & LV_OBJ_FLAG_HIDDEN) != 0u, "with the Jetson away neither the picture nor its caption shows");
    UiLvgl_SetImage(&ui, NULL);
    UiLvgl_SetImage(NULL, &marker);
    st.link = UI_LINK_OK;
    UiLvgl_Apply(&ui, &st);
    CHECK((ui.w[img].mark->flags & LV_OBJ_FLAG_HIDDEN) != 0u, "without a picture the picture is hidden again");

    /* readings */
    memset(longest, 'x', sizeof longest - 1u);
    longest[sizeof longest - 1u] = '\0';
    UiLvgl_SetReading(&ui, UI_SIG_ROBOT_X_MM, longest, 99u);
    UiLvgl_Read(&ui, &st, UI_SIG_ROBOT_X_MM, &face);
    CHECK(strlen(face.text) == UILV_READING_MAX - 1u && face.tone == UILV_TONE_PLAIN, "a long reading is cut and a tone that does not exist is plain");
    UiLvgl_SetReading(&ui, UI_SIG_ROBOT_X_MM, NULL, UILV_TONE_WARN);
    UiLvgl_Read(&ui, &st, UI_SIG_ROBOT_X_MM, &face);
    CHECK(face.text[0] == '\0' && face.tone == UILV_TONE_WARN, "a reading with no text is empty with its tone");
    UiLvgl_SetReading(&ui, UI_SIG_COUNT, "1", 0u);
    UiLvgl_SetReading(NULL, UI_SIG_ROBOT_X_MM, "1", 0u);
    UiLvgl_Read(&ui, &st, UI_SIG_JETSON_CPU_LOAD_PCT, &face);
    CHECK(strcmp(face.text, "23") == 0, "a reading of the Jetson shows while the Jetson answers");
    st.link = UI_LINK_SPI_FAULT;
    UiLvgl_Read(&ui, &st, UI_SIG_JETSON_CPU_LOAD_PCT, &face);
    CHECK(strcmp(face.text, "--") == 0 && face.tone == UILV_TONE_MUTED, "and reads -- while the Jetson is away, whatever was set");
    UiLvgl_Read(&ui, &st, UI_SIG_JETSON_SAFETY_LEVEL, &face);
    CHECK(strcmp(face.text, ui_texts[UI_T_SYS_NOT_CONFIRMED][0]) == 0 && face.tone == UILV_TONE_MUTED, "the safety level says it is not confirmed while the Jetson is away");
    UiLvgl_Read(NULL, &st, UI_SIG_ROBOT_Y_MM, &face);
    CHECK(face.text[0] == '\0' && face.tone == UILV_TONE_PLAIN, "a reading nobody set is empty");
    UiLvgl_Read(&ui, &st, 250u, &face);
    CHECK(face.text[0] == '\0' && face.tone == UILV_TONE_PLAIN, "a signal that does not exist reads as nothing");
    UiLvgl_Read(&ui, NULL, UI_SIG_UI_MODE, &face);
    CHECK(face.text[0] == '\0', "no state reads as nothing");
    UiLvgl_Read(&ui, &st, UI_SIG_UI_MODE, NULL);
}

static void test_states_that_never_come_up(void)
{
    ui_state_t st;
    UiLvglFace face;
    unsigned i;
    make_state(&st, 0u);
    /* values the view-model never produces still read as something and never run past the tables */
    st.mode = 77u;
    st.banner = 77u;
    st.zone_level = 77u;
    st.bus = UI_BUS_OFF;
    st.link = UI_LINK_OK;
    UiLvgl_Read(NULL, &st, UI_SIG_UI_MODE, &face);
    CHECK(strcmp(face.text, ui_texts[uilv_mode_text[0]][0]) == 0, "a mode that does not exist reads as the first");
    UiLvgl_Read(NULL, &st, UI_SIG_UI_BANNER, &face);
    CHECK(strcmp(face.text, ui_texts[uilv_banner_text[0]][0]) == 0, "a banner that does not exist reads as the first");
    UiLvgl_Read(NULL, &st, UI_SIG_JETSON_SAFETY_LEVEL, &face);
    CHECK(strcmp(face.text, ui_texts[uilv_zone_text[UI_ZONE_UNKNOWN]][0]) == 0 && face.tone == UILV_TONE_DANGER, "a zone level that does not exist reads as unknown");
    UiLvgl_Read(NULL, &st, UI_SIG_STACK_CAN_STATE, &face);
    CHECK(strcmp(face.text, ui_texts[UI_T_LINK_BUS_OFF][0]) == 0 && face.tone == UILV_TONE_DANGER, "the bus off reads as such");
    st.bus = UI_BUS_WARN;
    UiLvgl_Read(NULL, &st, UI_SIG_STACK_CAN_STATE, &face);
    CHECK(strcmp(face.text, ui_texts[UI_T_LINK_BUS_WARN][0]) == 0 && face.tone == UILV_TONE_WARN, "the bus in warning reads as such");
    for (i = 0u; i < 4u; i++) {
        const unsigned tones[4] = {UILV_TONE_WARN, UILV_TONE_OK, UILV_TONE_DANGER, UILV_TONE_DANGER};
        st.link = (uint8_t)i;
        UiLvgl_Read(NULL, &st, UI_SIG_JETSON_LINK, &face);
        CHECK(face.tone == tones[i], "the link of the Jetson reads in the tone of its state");
    }
    st.seen_heartbeat = 1u;
    st.last_heartbeat = 500u;
    st.now = 100u;
    UiLvgl_Read(NULL, &st, UI_SIG_JETSON_AGE_MS, &face);
    CHECK(strcmp(face.text, "0") == 0, "a heartbeat in the future reads as age 0");
    st.moving = 1u;
    UiLvgl_Read(NULL, &st, UI_SIG_ROBOT_MOVING, &face);
    CHECK(strcmp(face.text, "1") == 0 && face.tone == UILV_TONE_WARN, "motion reads 1 in amber");
    st.jog_armed_until = 0u;
    UiLvgl_Read(NULL, &st, UI_SIG_UI_JOG_ARM_LEFT_S, &face);
    CHECK(strcmp(face.text, "0") == 0, "no jog armed leaves no seconds");
    st.alarms = 0u;
    UiLvgl_Read(NULL, &st, UI_SIG_UI_ALARM_COUNT, &face);
    CHECK(strcmp(face.text, "0") == 0 && face.tone == UILV_TONE_OK, "no alarm reads 0 in green");
    st.alarms = 0x3FFu;
    UiLvgl_Read(NULL, &st, UI_SIG_UI_ALARM_COUNT, &face);
    CHECK(strcmp(face.text, "10") == 0 && face.tone == UILV_TONE_DANGER, "ten alarms read 10 in red");
    st.cfg.operator_pin_enabled = 1u;
    st.pin_unlocked = 0u;
    UiLvgl_Read(NULL, &st, UI_SIG_UI_LOCKED, &face);
    CHECK(strcmp(face.text, ui_texts[UI_T_LOCK_STATE_LOCKED][0]) == 0, "a locked panel reads locked");
    st.pin_unlocked = 1u;
    UiLvgl_Read(NULL, &st, UI_SIG_UI_LOCKED, &face);
    CHECK(strcmp(face.text, ui_texts[UI_T_LOCK_STATE_OPEN][0]) == 0, "an unlocked panel reads open");
}

static void test_touch(void)
{
    unsigned s;
    struct lv_event_t ev;
    lv_obj_t *box;
    build_normal();
    s = (unsigned)slot_of_action(UI_ACTID_STOP);
    box = ui.w[s].box;
    ev.user = box->user;
    ev.code = LV_EVENT_PRESSED;
    box->cb(&ev);
    CHECK(touches == 1u && last_action == UI_ACTID_STOP && last_down == 1, "a press on the STOP button reports the stop action down");
    ev.code = LV_EVENT_RELEASED;
    box->cb(&ev);
    CHECK(touches == 2u && last_action == UI_ACTID_STOP && last_down == 0, "a release reports it up");
    ev.code = LV_EVENT_PRESS_LOST;
    box->cb(&ev);
    CHECK(touches == 3u && last_down == 0, "a finger that leaves the button reports it up");
    ev.code = LV_EVENT_CLICKED;
    box->cb(&ev);
    CHECK(touches == 3u, "an event that is not a press or a release reports nothing");
    ev.user = NULL;
    ev.code = LV_EVENT_PRESSED;
    box->cb(&ev);
    CHECK(touches == 3u, "an event with no widget reports nothing");
    ports.touch = NULL;
    ui.ports.touch = NULL;
    ev.user = box->user;
    box->cb(&ev);
    CHECK(touches == 3u, "a board with no touch port is not called");
}

int main(void)
{
    test_objects();
    test_creation_failures();
    test_vectors();
    test_caching_and_screens();
    test_buttons_tabs_toggle();
    test_alarm_list();
    test_camera_and_readings();
    test_states_that_never_come_up();
    test_touch();
    if (failures != 0) {
        printf("ui_lvgl host tests FAILED: %d\n", failures);
        return 1;
    }
    printf("ui_lvgl host logic tests passed\n");
    return 0;
}
