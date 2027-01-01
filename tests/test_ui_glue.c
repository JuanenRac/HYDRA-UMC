/* =============================================================================
 * HYDRA-UMC Firmware - tests/test_ui_glue.c
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * Host test of the glue of the display chain (src/mcu_stm32h757/Common/ui_glue.h) against doubles: a recording panel (reset line, waits, DCS writes), a library that answers what
 * the test says, a copy engine that can fail and a GT911 on a fake I2C bus. It checks the start-up order with the real table of config/panel.cfg, the refusal of every bad
 * configuration before anything is touched, the degraded interface after a panel that does not start (nothing is drawn, nothing waits, the library is still told its flush is
 * done), the tick (catch-up) and the pace, the copy job of a flush, and the touch input (poll time, repeated sample, a failing controller gives a released sample, no controller
 * at start leaves the display working). Evidence: simulator.
 *
 *   cc -std=c11 -Wall -Wextra -Isrc/mcu_stm32h757/Common -o test_ui_glue tests/test_ui_glue.c
 */
#include <stdio.h>
#include <string.h>

#include "panel_init_table.h"
#include "ui_glue.h"

static int failures = 0;
#define CHECK(cond, msg) do { if (!(cond)) { printf("  FAIL: %s (line %d)\n", (msg), __LINE__); failures++; } } while (0)

/* ---- the doubles ---- */
static char log_text[512];
static unsigned log_length;
static unsigned dcs_writes, dcs_fail_at;
static uint32_t lib_answer;
static unsigned ticks_fed, ready_calls, copies;
static uint32_t last_tick_ms;
static Dma2dJob last_job;
static int dma_result;

static void note(const char *text)
{
    const unsigned n = (unsigned)strlen(text);
    if (log_length + n < sizeof log_text - 1u) { memcpy(log_text + log_length, text, n + 1u); log_length += n; }
}

static void p_reset(void *ctx, int level) { (void)ctx; note(level ? "R1 " : "R0 "); }
static void p_delay(void *ctx, uint32_t ms) { (void)ctx; char t[16]; snprintf(t, sizeof t, "W%lu ", (unsigned long)ms); note(t); }
static int p_dcs(void *ctx, uint8_t command, const uint8_t *params, uint8_t count)
{
    (void)ctx; (void)params; (void)count;
    char t[16];
    snprintf(t, sizeof t, "C%02X ", command);
    note(t);
    dcs_writes++;
    return (dcs_fail_at && dcs_writes == dcs_fail_at) ? 1 : 0;
}

static uint32_t l_handler(void *ctx) { (void)ctx; return lib_answer; }
static void l_tick(void *ctx, uint32_t ms) { (void)ctx; ticks_fed += ms; last_tick_ms = ms; }
static void l_ready(void *ctx) { (void)ctx; ready_calls++; }
static int l_dma(void *ctx, const Dma2dJob *job) { (void)ctx; copies++; last_job = *job; return dma_result; }

static uint8_t regs[0x10000];
static unsigned pointer;
static int bus_fail;

static int b_write(void *ctx, uint8_t a, const uint8_t *d, uint16_t n)
{
    (void)ctx; (void)a;
    if (bus_fail || n < 2U) return 1;
    pointer = (unsigned)((d[0] << 8) | d[1]);
    if (n > 2U) memcpy(regs + pointer, d + 2, (size_t)n - 2U);
    return 0;
}

static int b_read(void *ctx, uint8_t a, uint8_t *d, uint16_t n)
{
    (void)ctx; (void)a;
    if (bus_fail) return 1;
    memcpy(d, regs + pointer, n);
    return 0;
}

static void touch_frame(unsigned count, unsigned x, unsigned y)
{
    regs[GT911_REG_STATUS] = (uint8_t)(0x80U | count);
    regs[GT911_REG_POINT0 + 1] = (uint8_t)(x & 0xFFU);
    regs[GT911_REG_POINT0 + 2] = (uint8_t)(x >> 8);
    regs[GT911_REG_POINT0 + 3] = (uint8_t)(y & 0xFFU);
    regs[GT911_REG_POINT0 + 4] = (uint8_t)(y >> 8);
}

static void reset_doubles(void)
{
    memset(log_text, 0, sizeof log_text);
    log_length = 0u;
    dcs_writes = 0u;
    dcs_fail_at = 0u;
    lib_answer = 20u;
    ticks_fed = 0u;
    ready_calls = 0u;
    copies = 0u;
    dma_result = 0;
    memset(regs, 0, sizeof regs);
    regs[GT911_REG_ID] = '9';
    regs[GT911_REG_ID + 1] = '1';
    regs[GT911_REG_ID + 2] = '1';
    pointer = 0u;
    bus_fail = 0;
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
    c.init_steps = g_panel_init;
    c.init_count = PANEL_INIT_STEPS;
    c.panel_timing.reset_low_ms = PANEL_INIT_RESET_LOW_MS;
    c.panel_timing.reset_high_ms = PANEL_INIT_RESET_HIGH_MS;
    c.panel_ops.reset_line = p_reset; c.panel_ops.delay_ms = p_delay; c.panel_ops.dcs_write = p_dcs;
    c.use_touch = 1u;
    c.touch.address7 = GT911_ADDR_PRIMARY; c.touch.raw_width = 1280u; c.touch.raw_height = 720u; c.touch.width = 1280u; c.touch.height = 720u;
    c.touch_bus.write = b_write; c.touch_bus.read = b_read;
    c.touch_poll_ms = 10u;
    return c;
}

static unsigned points_seen;
static int point_x, point_y;
static void l_point(int x, int y, int pressed)
{
    points_seen += pressed ? 1u : 0u;
    point_x = x;
    point_y = y;
}

static UiGlueOps good_ops(void)
{
    UiGlueOps o;
    o.lib_handler = l_handler; o.lib_tick = l_tick; o.lib_flush_ready = l_ready; o.dma_copy = l_dma; o.ctx = 0; o.touch_point = 0;
    return o;
}

static void test_start_in_order(void)
{
    UiGlue g;
    UiGlueConfig c = good_config();
    UiGlueOps o = good_ops();
    reset_doubles();
    CHECK(UiGlue_Start(&g, &c, &o, 1000u) == UIG_OK, "a good configuration starts");
    CHECK(strcmp(log_text, "R0 W10 R1 W120 C11 W120 C29 W20 ") == 0, "reset low, wait, reset high, wait, then the table of config/panel.cfg each with its wait");
    CHECK(UiGlue_Running(&g) && g.touch_ok == 1u && g.panel_error == 0, "running, touch controller found");
    CHECK(g.flush_plan.lines == 72u && g.flush_plan.strips == 10u, "the render buffer holds 72 lines");
    CHECK(UiGlue_Running(0) == 0, "nothing is running without a state");
}

static void test_refusals_touch_nothing(void)
{
    UiGlue g;
    UiGlueConfig c;
    UiGlueOps o = good_ops(), bad = good_ops();
    reset_doubles();
    c = good_config();
    CHECK(UiGlue_Start(0, &c, &o, 0u) == UIG_E_ARG && UiGlue_Start(&g, 0, &o, 0u) == UIG_E_ARG && UiGlue_Start(&g, &c, 0, 0u) == UIG_E_ARG, "missing arguments");
    bad.lib_handler = 0; CHECK(UiGlue_Start(&g, &c, &bad, 0u) == UIG_E_ARG, "no handler");
    bad = o; bad.lib_tick = 0; CHECK(UiGlue_Start(&g, &c, &bad, 0u) == UIG_E_ARG, "no tick");
    bad = o; bad.lib_flush_ready = 0; CHECK(UiGlue_Start(&g, &c, &bad, 0u) == UIG_E_ARG, "no flush-ready");
    bad = o; bad.dma_copy = 0; CHECK(UiGlue_Start(&g, &c, &bad, 0u) == UIG_E_ARG, "no copy");
    c.tick.handler_min_ms = 0u; CHECK(UiGlue_Start(&g, &c, &o, 0u) == UIG_E_CONFIG, "a bad tick");
    c = good_config(); c.touch_poll_ms = 0u; CHECK(UiGlue_Start(&g, &c, &o, 0u) == UIG_E_CONFIG, "a poll time of 0");
    c.touch_poll_ms = 1001u; CHECK(UiGlue_Start(&g, &c, &o, 0u) == UIG_E_CONFIG, "a poll time over 1000");
    c = good_config(); c.flush.buffer_kb = 3u; CHECK(UiGlue_Start(&g, &c, &o, 0u) == UIG_E_CONFIG, "a bad render buffer");
    c = good_config(); c.touch.address7 = 0x20u; CHECK(UiGlue_Start(&g, &c, &o, 0u) == UIG_E_CONFIG, "a bad touch address");
    c.use_touch = 0u; CHECK(UiGlue_Start(&g, &c, &o, 0u) == UIG_OK, "the touch numbers are not checked when there is no touch");
    CHECK(log_text[0] != 0, "(that last start did run the panel)");
    reset_doubles();
    c = good_config(); c.touch_poll_ms = 0u; (void)UiGlue_Start(&g, &c, &o, 0u);
    CHECK(log_text[0] == 0 && dcs_writes == 0u, "a refused configuration never reset the panel nor sent a command");
    CHECK(g.started == 0u && UiGlue_Step(&g, 5u) == 0u, "and nothing runs");
}

static void test_a_panel_that_does_not_start_degrades(void)
{
    UiGlue g;
    UiGlueConfig c = good_config();
    UiGlueOps o = good_ops();
    UfpArea a = {0, 0, 99, 49};
    TouchSample s;
    reset_doubles();
    dcs_fail_at = 2u; /* the display-on is refused */
    CHECK(UiGlue_Start(&g, &c, &o, 0u) == UIG_E_PANEL && g.panel_error == PANEL_E_WRITE && g.panel_failed_step == 1u, "the host refuses the second command: the step is given");
    CHECK(g.degraded == 1u && UiGlue_Running(&g) == 0, "the interface is degraded");
    CHECK(UiGlue_Step(&g, 50u) == 0u && ticks_fed == 0u, "a degraded task does not feed the library nor sleep");
    CHECK(UiGlue_Flush(&g, &a, 0x24000000u) == UIG_E_STATE && ready_calls == 1u && copies == 0u, "a flush is not drawn but the library is told it is done");
    s = UiGlue_Touch(&g, 100u);
    CHECK(s.pressed == 0u, "no touch");

    reset_doubles();
    c = good_config();
    static const PanelStep no_display_on[] = {{0x11, 0, NULL, 120}};
    c.init_steps = no_display_on; c.init_count = 1u;
    CHECK(UiGlue_Start(&g, &c, &o, 0u) == UIG_E_PANEL && g.panel_error == PANEL_E_SEQUENCE && log_text[0] == 0, "a table without display-on is refused before the reset");
    c = good_config(); c.init_steps = NULL;
    CHECK(UiGlue_Start(&g, &c, &o, 0u) == UIG_E_ARG && g.panel_error == PANEL_E_ARG && log_text[0] == 0, "no table at all");
    c = good_config(); c.panel_ops.dcs_write = NULL;
    CHECK(UiGlue_Start(&g, &c, &o, 0u) == UIG_E_ARG && log_text[0] == 0, "no DCS operation");
}

static void test_tick_and_pace(void)
{
    UiGlue g;
    UiGlueConfig c = good_config();
    UiGlueOps o = good_ops();
    reset_doubles();
    (void)UiGlue_Start(&g, &c, &o, 1000u);
    lib_answer = 20u;
    CHECK(UiGlue_Step(&g, 1000u) == 20u && ticks_fed == 0u, "nothing went by: nothing is fed; the library's 20 ms are kept");
    CHECK(UiGlue_Step(&g, 1007u) == 20u && ticks_fed == 7u, "7 ms fed");
    lib_answer = 1u;
    CHECK(UiGlue_Step(&g, 1010u) == 5u && ticks_fed == 10u, "a 1 ms answer is held to the minimum of 5");
    lib_answer = UTP_NO_TIMER_READY;
    CHECK(UiGlue_Step(&g, 1011u) == 33u, "no timer ready: the maximum of 33");
    CHECK(UiGlue_Step(&g, 6011u) == 33u && last_tick_ms == 100u && g.n.stalls == 1u, "a stall of 5 s is fed as the catch-up of 100 ms and counted");
    CHECK(UiGlue_Step(&g, 6016u) == 33u && last_tick_ms == 5u && g.n.stalls == 1u, "and the next pass is normal again");
    /* the 32 bit clock wraps */
    UiGlue_Start(&g, &c, &o, 0xFFFFFFF8u);
    ticks_fed = 0u;
    (void)UiGlue_Step(&g, 4u);
    CHECK(ticks_fed == 12u, "across the wrap of the clock 12 ms went by");
}

static void test_flush(void)
{
    UiGlue g;
    UiGlueConfig c = good_config();
    UiGlueOps o = good_ops();
    UfpArea whole_strip = {0, 0, 1279, 71}, small = {10, 20, 19, 29}, outside = {1270, 0, 1280, 5}, inverted = {5, 5, 4, 5}, negative = {-1, 0, 5, 5};
    reset_doubles();
    (void)UiGlue_Start(&g, &c, &o, 0u);
    CHECK(UiGlue_Flush(&g, &whole_strip, 0x24000000u) == UIG_OK && copies == 1u && ready_calls == 1u, "a strip is copied and the library told");
    CHECK(last_job.omar == 0xD0000000u && last_job.nlr == ((1280u << 16) | 72u) && last_job.fgmar == 0x24000000u && last_job.oor == 0u, "to the start of the frame buffer, 1280 by 72, no offset");
    CHECK(UiGlue_Flush(&g, &small, 0x24001000u) == UIG_OK, "a small area");
    CHECK(last_job.omar == 0xD0000000u + 20u * 2560u + 10u * 2u && last_job.nlr == ((10u << 16) | 10u) && last_job.oor == 1270u && last_job.fgor == 0u, "at its place in the picture, lines of the area's width in the buffer");
    CHECK(UiGlue_Flush(&g, &outside, 0x24000000u) == UIG_E_AREA && UiGlue_Flush(&g, &inverted, 0x24000000u) == UIG_E_AREA && UiGlue_Flush(&g, &negative, 0x24000000u) == UIG_E_AREA, "an area outside, inverted or negative is refused");
    CHECK(g.n.flush_refused == 3u && copies == 2u && ready_calls == 5u, "refused areas are counted, not copied, and the library is told each time");
    CHECK(UiGlue_Flush(&g, &small, 0x24001002u) == UIG_E_CONFIG && ready_calls == 6u && g.n.flush_refused == 4u, "a source address that is not word aligned is refused");
    dma_result = 1;
    CHECK(UiGlue_Flush(&g, &small, 0x24001000u) == UIG_E_DMA && g.n.flush_failed == 1u && ready_calls == 7u, "a copy that fails is counted and the library is still told");
    dma_result = 0;
    CHECK(UiGlue_Flush(&g, &small, 0x24001000u) == UIG_OK && g.n.flushes == 3u, "and the next one works");
    CHECK(UiGlue_Flush(0, &small, 0u) == UIG_E_ARG && UiGlue_Flush(&g, 0, 0u) == UIG_E_ARG, "missing arguments");
}

static void test_touch(void)
{
    UiGlue g;
    UiGlueConfig c = good_config();
    UiGlueOps o = good_ops();
    TouchSample s;
    reset_doubles();
    (void)UiGlue_Start(&g, &c, &o, 1000u);
    touch_frame(1u, 640u, 360u);
    s = UiGlue_Touch(&g, 1005u);
    CHECK(s.pressed == 0u && g.n.touch_polls == 0u, "before the poll time nothing is asked of the controller");
    s = UiGlue_Touch(&g, 1010u);
    CHECK(s.pressed == 1u && s.x == 640u && s.y == 360u && g.n.touch_polls == 1u, "after it the press is read at its place");
    s = UiGlue_Touch(&g, 1020u);
    CHECK(s.pressed == 1u && s.x == 640u && g.n.touch_polls == 2u, "no new frame: the same sample again");
    touch_frame(0u, 0u, 0u);
    s = UiGlue_Touch(&g, 1030u);
    CHECK(s.pressed == 0u, "a frame with no point is a release");
    touch_frame(1u, 100u, 50u);
    (void)UiGlue_Touch(&g, 1040u);
    bus_fail = 1;
    s = UiGlue_Touch(&g, 1050u);
    CHECK(s.pressed == 0u && g.n.touch_errors == 1u, "a controller that stops answering gives a released sample, not a held press");
    bus_fail = 0;
    touch_frame(1u, 1500u, 50u);
    s = UiGlue_Touch(&g, 1060u);
    CHECK(s.pressed == 0u && g.n.touch_errors == 2u, "a point outside the raw size is an error and a release");
    touch_frame(1u, 7u, 9u);
    s = UiGlue_Touch(&g, 1070u);
    CHECK(s.pressed == 1u && s.x == 7u && s.y == 9u, "and the controller is read again at once when it is fine");

    /* a second finger reaches the fast path while the first one rests on the glass */
    o.touch_point = l_point;
    points_seen = 0u;
    (void)UiGlue_Start(&g, &c, &o, 1000u);
    touch_frame(2u, 100u, 50u);
    regs[GT911_REG_POINT0 + 8 + 1] = (uint8_t)(1100u & 0xFFu);
    regs[GT911_REG_POINT0 + 8 + 2] = (uint8_t)(1100u >> 8);
    regs[GT911_REG_POINT0 + 8 + 3] = (uint8_t)(650u & 0xFFu);
    regs[GT911_REG_POINT0 + 8 + 4] = (uint8_t)(650u >> 8);
    s = UiGlue_Touch(&g, 1010u);
    CHECK(s.x == 100u && points_seen == 2u && point_x == 1100 && point_y == 650, "every point of the frame is handed over");
    (void)UiGlue_Touch(&g, 1020u);
    CHECK(points_seen == 2u, "no new frame hands over nothing");

    /* no controller at start: the display works without touch */
    reset_doubles();
    bus_fail = 1;
    CHECK(UiGlue_Start(&g, &c, &o, 0u) == UIG_OK && g.touch_ok == 0u && UiGlue_Running(&g), "no controller at start is not an error");
    bus_fail = 0;
    touch_frame(1u, 1u, 1u);
    CHECK(UiGlue_Touch(&g, 500u).pressed == 0u && g.n.touch_polls == 0u, "it is not asked again");
    CHECK(UiGlue_Step(&g, 10u) != 0u, "the interface runs");
    /* the id is wrong */
    reset_doubles();
    regs[GT911_REG_ID] = 'X';
    CHECK(UiGlue_Start(&g, &c, &o, 0u) == UIG_OK && g.touch_ok == 0u, "another chip on the address is not taken for a GT911");
    /* touch switched off in the configuration */
    reset_doubles();
    c.use_touch = 0u;
    CHECK(UiGlue_Start(&g, &c, &o, 0u) == UIG_OK && g.touch_ok == 0u && UiGlue_Touch(&g, 100u).pressed == 0u, "no touch configured");
}

int main(void)
{
    test_start_in_order();
    test_refusals_touch_nothing();
    test_a_panel_that_does_not_start_degrades();
    test_tick_and_pace();
    test_flush();
    test_touch();
    if (failures) {
        printf("ui_glue: %d FAILED\n", failures);
        return 1;
    }
    printf("ui_glue: all passed\n");
    return 0;
}
