/* =============================================================================
 * HYDRA-UMC Firmware - tests/test_ui_task.c
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * Host test of the binding of the interface library (src/mcu_stm32h757/CM7/UiTask.c) against a double of the library (tests/stubs/ui_library/lvgl_double.h) that records what the binding creates
 * and calls: the display with the size and the format of the panel and the render buffer of the plan, the flush callback that ends in the copy job and in the flush-ready call, the
 * pointer input that reads the touch controller, the tick and the pace, and a panel that does not start (no display is created, the task does nothing). Evidence: simulator.
 *
 *   cc -std=c11 -Wall -Wextra -DHYDRA_UI_TASK=1 -DHYDRA_UI_LIBRARY_DOUBLE=1 -Itests/stubs/ui_library -Isrc/mcu_stm32h757/CM7 -Isrc/mcu_stm32h757/Common -o test_ui_task tests/test_ui_task.c src/mcu_stm32h757/CM7/UiTask.c
 */
#include <stdio.h>
#include <string.h>

#include "UiTask.h"
#include "lvgl_double.h"
#include "panel_init_table.h"

static int failures = 0;
#define CHECK(cond, msg) do { if (!(cond)) { printf("  FAIL: %s (line %d)\n", (msg), __LINE__); failures++; } } while (0)

/* ---- the library double ---- */
static lv_display_t the_display;
static lv_indev_t the_indev;
static int inits, displays_made, indevs_made, flush_ready_calls;
static int32_t made_w, made_h;
static lv_color_format_t made_format;
static void *made_buf1, *made_buf2;
static uint32_t made_buf_size;
static lv_display_flush_cb_t flush_cb;
static lv_indev_read_cb_t read_cb;
static lv_indev_type_t indev_type;
static uint32_t ticks_total, timer_answer;

void lv_init(void) { inits++; displays_made = 0; indevs_made = 0; flush_ready_calls = 0; ticks_total = 0u; flush_cb = 0; read_cb = 0; }
lv_display_t *lv_display_create(int32_t w, int32_t h) { displays_made++; made_w = w; made_h = h; return &the_display; }
void lv_display_set_color_format(lv_display_t *d, lv_color_format_t f) { (void)d; made_format = f; }
void lv_display_set_buffers(lv_display_t *d, void *b1, void *b2, uint32_t size, lv_display_render_mode_t m) { (void)d; (void)m; made_buf1 = b1; made_buf2 = b2; made_buf_size = size; }
void lv_display_set_flush_cb(lv_display_t *d, lv_display_flush_cb_t cb) { (void)d; flush_cb = cb; }
void lv_display_flush_ready(lv_display_t *d) { CHECK(d == &the_display, "the flush is ended on the display that was made"); flush_ready_calls++; }
lv_indev_t *lv_indev_create(void) { indevs_made++; return &the_indev; }
void lv_indev_set_type(lv_indev_t *i, lv_indev_type_t t) { (void)i; indev_type = t; }
void lv_indev_set_read_cb(lv_indev_t *i, lv_indev_read_cb_t cb) { (void)i; read_cb = cb; }
void lv_tick_inc(uint32_t ms) { ticks_total += ms; }
uint32_t lv_timer_handler(void) { return timer_answer; }

/* ---- the board doubles ---- */
static uint32_t clock_ms;
static uint32_t now(void) { return clock_ms; }
static int copies, copy_result;
static Dma2dJob last_job;
static int copy_job(const Dma2dJob *job) { copies++; last_job = *job; return copy_result; }

static unsigned dcs_writes, dcs_fail_at;
static void p_reset(void *c, int level) { (void)c; (void)level; }
static void p_delay(void *c, uint32_t ms) { (void)c; (void)ms; }
static int p_dcs(void *c, uint8_t command, const uint8_t *p, uint8_t n) { (void)c; (void)command; (void)p; (void)n; dcs_writes++; return (dcs_fail_at && dcs_writes == dcs_fail_at) ? 1 : 0; }

static uint8_t regs[0x10000];
static unsigned pointer;
static int bus_fail;
static int b_write(void *c, uint8_t a, const uint8_t *d, uint16_t n)
{
    (void)c; (void)a;
    if (bus_fail || n < 2U) return 1;
    pointer = (unsigned)((d[0] << 8) | d[1]);
    if (n > 2U) memcpy(regs + pointer, d + 2, (size_t)n - 2U);
    return 0;
}
static int b_read(void *c, uint8_t a, uint8_t *d, uint16_t n) { (void)c; (void)a; if (bus_fail) return 1; memcpy(d, regs + pointer, n); return 0; }

static void reset_doubles(void)
{
    inits = 0; copies = 0; copy_result = 0; dcs_writes = 0u; dcs_fail_at = 0u; bus_fail = 0; clock_ms = 1000u; timer_answer = 20u;
    made_buf1 = made_buf2 = 0;
    memset(regs, 0, sizeof regs);
    regs[GT911_REG_ID] = '9'; regs[GT911_REG_ID + 1] = '1'; regs[GT911_REG_ID + 2] = '1';
}

static UiGlueConfig good_config(void)
{
    UiGlueConfig c;
    memset(&c, 0, sizeof c);
    c.tick.catchup_max_ms = 100u; c.tick.handler_min_ms = 5u; c.tick.handler_max_ms = 33u;
    c.flush.buffer_kb = 180u; c.flush.buffers = 1u;
    c.panel.width = 1280u; c.panel.height = 720u; c.panel.hsync = 4u; c.panel.hbp = 60u; c.panel.hfp = 60u;
    c.panel.vsync = 4u; c.panel.vbp = 16u; c.panel.vfp = 16u; c.panel.format = DISPLAY_FMT_RGB565;
    (void)Display_PlanMake(&c.panel, 0xD0000000u, 0x400000u, &c.display);
    c.init_steps = g_panel_init; c.init_count = PANEL_INIT_STEPS;
    c.panel_timing.reset_low_ms = PANEL_INIT_RESET_LOW_MS; c.panel_timing.reset_high_ms = PANEL_INIT_RESET_HIGH_MS;
    c.panel_ops.reset_line = p_reset; c.panel_ops.delay_ms = p_delay; c.panel_ops.dcs_write = p_dcs;
    c.use_touch = 1u;
    c.touch.address7 = GT911_ADDR_PRIMARY; c.touch.raw_width = 1280u; c.touch.raw_height = 720u; c.touch.width = 1280u; c.touch.height = 720u;
    c.touch_bus.write = b_write; c.touch_bus.read = b_read;
    c.touch_poll_ms = 10u;
    return c;
}

static char buf1[64], buf2[64];

static void test_init_and_creation(void)
{
    UiGlueConfig c = good_config();
    UiTaskPorts ports = {now, copy_job};
    reset_doubles();
    CHECK(UiTask_Init(&c, &ports, buf1, 0) == UIG_OK, "a good start");
    CHECK(inits == 1 && displays_made == 1 && indevs_made == 1, "the library is started once, one display, one input");
    CHECK(made_w == 1280 && made_h == 720 && made_format == LV_COLOR_FORMAT_RGB565, "the display has the size and the format of the panel");
    CHECK(made_buf1 == buf1 && made_buf2 == 0 && made_buf_size == 72u * 2560u, "the render buffer of the plan: 72 lines");
    CHECK(flush_cb != 0 && read_cb != 0 && indev_type == LV_INDEV_TYPE_POINTER, "the flush callback and a pointer input");
    CHECK(dcs_writes == PANEL_INIT_STEPS && UiTask_State()->started == 1u && UiTask_State()->degraded == 0u, "the table of the panel was sent");

    /* two buffers, 32 bits, no touch controller present */
    c = good_config();
    c.flush.buffers = 2u; c.panel.format = DISPLAY_FMT_ARGB8888;
    reset_doubles();
    bus_fail = 1;
    CHECK(UiTask_Init(&c, &ports, buf1, buf2) == UIG_OK, "two buffers in 32 bits");
    CHECK(made_buf2 == buf2 && made_format == LV_COLOR_FORMAT_ARGB8888, "both buffers and the 32 bit format");
    CHECK(indevs_made == 0, "no touch controller answered: no input is created, the display is");
}

static void test_refusals(void)
{
    UiGlueConfig c = good_config();
    UiTaskPorts ports = {now, copy_job}, no_clock = {0, copy_job}, no_copy = {now, 0};
    reset_doubles();
    CHECK(UiTask_Init(0, &ports, buf1, 0) == UIG_E_ARG && UiTask_Init(&c, 0, buf1, 0) == UIG_E_ARG && UiTask_Init(&c, &ports, 0, 0) == UIG_E_ARG, "missing arguments");
    CHECK(UiTask_Init(&c, &no_clock, buf1, 0) == UIG_E_ARG && UiTask_Init(&c, &no_copy, buf1, 0) == UIG_E_ARG, "a port that is missing");
    c.flush.buffers = 2u;
    CHECK(UiTask_Init(&c, &ports, buf1, 0) == UIG_E_ARG, "two buffers asked for and one given");
    c = good_config(); c.tick.handler_max_ms = 5000u;
    CHECK(UiTask_Init(&c, &ports, buf1, 0) == UIG_E_CONFIG && displays_made == 0 && dcs_writes == 0u, "a bad number: no display and the panel was not touched");
}

static void test_a_dark_panel_runs_nothing(void)
{
    UiGlueConfig c = good_config();
    UiTaskPorts ports = {now, copy_job};
    reset_doubles();
    dcs_fail_at = 1u;
    CHECK(UiTask_Init(&c, &ports, buf1, 0) == UIG_E_PANEL, "a panel that does not start");
    CHECK(displays_made == 0 && indevs_made == 0 && UiTask_State()->degraded == 1u, "no display and no input are created");
    clock_ms = 1100u;
    CHECK(UiTask_Step() == 0u && ticks_total == 0u, "the task feeds nothing and asks for no sleep");
}

static void test_flush_tick_and_touch(void)
{
    UiGlueConfig c = good_config();
    UiTaskPorts ports = {now, copy_job};
    lv_area_t area = {0, 0, 1279, 71}, bad = {0, 0, 1280, 71};
    lv_indev_data_t data;
    reset_doubles();
    (void)UiTask_Init(&c, &ports, buf1, 0);

    /* the library gives an area: the copy job is run and the library is told */
    flush_cb(&the_display, &area, (uint8_t *)(uintptr_t)0x24000000u);
    CHECK(copies == 1 && flush_ready_calls == 1 && last_job.omar == 0xD0000000u && last_job.fgmar == 0x24000000u && last_job.nlr == ((1280u << 16) | 72u), "a flush is copied and ended");
    flush_cb(&the_display, &bad, (uint8_t *)(uintptr_t)0x24000000u);
    CHECK(copies == 1 && flush_ready_calls == 2u, "an area outside the picture is not copied but the library is not left waiting");
    copy_result = 1;
    flush_cb(&the_display, &area, (uint8_t *)(uintptr_t)0x24000000u);
    CHECK(copies == 2 && flush_ready_calls == 3 && UiTask_State()->n.flush_failed == 1u, "a failed copy is counted and the library is told");

    /* the tick and the pace */
    clock_ms = 1000u + 7u;
    timer_answer = 1u;
    CHECK(UiTask_Step() == 5u && ticks_total == 7u, "7 ms fed and the answer of 1 ms held to the minimum");
    timer_answer = 0xFFFFFFFFu;
    clock_ms += 9000u;
    CHECK(UiTask_Step() == 33u && ticks_total == 107u, "after a stall the catch-up is fed, not the whole stall");

    /* the input */
    regs[GT911_REG_STATUS] = 0x81u;
    regs[GT911_REG_POINT0 + 1] = 0x00u; regs[GT911_REG_POINT0 + 2] = 0x02u; /* x = 512 */
    regs[GT911_REG_POINT0 + 3] = 0x64u; regs[GT911_REG_POINT0 + 4] = 0x00u; /* y = 100 */
    clock_ms += 50u;
    memset(&data, 0, sizeof data);
    read_cb(&the_indev, &data);
    CHECK(data.state == LV_INDEV_STATE_PRESSED && data.point.x == 512 && data.point.y == 100, "a press is given at its place");
    bus_fail = 1;
    clock_ms += 50u;
    read_cb(&the_indev, &data);
    CHECK(data.state == LV_INDEV_STATE_RELEASED, "a controller that stops answering gives a release");
}

int main(void)
{
    CHECK(UiTask_Step() == 0u, "a task that was never started does nothing");
    test_init_and_creation();
    test_refusals();
    test_a_dark_panel_runs_nothing();
    test_flush_tick_and_touch();
    if (failures) {
        printf("ui_task: %d FAILED\n", failures);
        return 1;
    }
    printf("ui_task: all passed\n");
    return 0;
}
