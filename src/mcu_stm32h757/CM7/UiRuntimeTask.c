/* =============================================================================
 * HYDRA-UMC - src/mcu_stm32h757/CM7/UiRuntimeTask.c
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * The task of the interface on the CM7; see UiRuntimeTask.h.
 * ========================================================================== */
#include "UiRuntimeTask.h"

#if HYDRA_UI_RUNTIME_CM7

#include <string.h>

#include "ui_pin_fram.h"
#include "ui_pin_order_fram.h"
#include "ui_screens.h"

static ui_runtime_t g_rt;
static ui_pin_store_t g_pin;
static ui_pin_fram_t g_pin_adapter;
static FramI2c_t g_fram;
static ui_pin_order_t g_pin_order;
static ui_pin_order_fram_t g_pin_order_cell;
static UiRuntimeTaskConfig g_cfg;
static int g_running;

/* the rectangle of the STOP button, from the table of the screens */
static int g_stop_found;
static int g_stop_x1, g_stop_y1, g_stop_x2, g_stop_y2;

/* The request of the stop: written by the touch (interrupt or task), read and cleared by the stack task. The reason goes in before the flag. */
static volatile uint8_t g_stop_reason;
static volatile uint8_t g_stop_pending;
static volatile uint32_t g_stop_requests;

/* The stack side: the request taken from the touch and not yet taken by the sink. Only the task that calls UiRuntimeTask_PumpStop touches these. */
static int g_stop_held;
static uint8_t g_stop_held_reason;
static uint32_t g_stop_delivered;
static uint32_t g_stop_refused;

static int UiRuntimeTask_NoFramRead(void *context, uint32_t offset, uint8_t *data, uint32_t length)
{
    (void)context;
    (void)offset;
    (void)data;
    (void)length;
    return 1; /* the store reads as unavailable: never as a PIN that is right */
}

static int UiRuntimeTask_NoFramWrite(void *context, uint32_t offset, const uint8_t *data, uint32_t length)
{
    (void)context;
    (void)offset;
    (void)data;
    (void)length;
    return 1;
}

static void UiRuntimeTask_LeaveStop(uint8_t reason)
{
    g_stop_reason = reason;
    g_stop_pending = 1u;
    g_stop_requests++;
}

static void UiRuntimeTask_SendStop(void *context, uint8_t reason)
{
    (void)context;
    UiRuntimeTask_LeaveStop(reason);
}

static void UiRuntimeTask_SendRelease(void *context)
{
    (void)context;
    if (g_cfg.send_release != NULL) g_cfg.send_release(g_cfg.port_ctx);
}

static void UiRuntimeTask_SendJog(void *context, uint8_t action)
{
    (void)context;
    if (g_cfg.send_jog != NULL) g_cfg.send_jog(g_cfg.port_ctx, action);
}

static void UiRuntimeTask_SaveSetting(void *context, uint8_t key, uint8_t value)
{
    (void)context;
    if (g_cfg.save_setting != NULL) g_cfg.save_setting(g_cfg.port_ctx, key, value);
}

static int UiRuntimeTask_FindStop(void)
{
    for (unsigned i = 0; i < UI_GLOBAL_WIDGET_COUNT; i++) {
        const ui_widget_t *w = &ui_global_widgets[i];
        if (w->kind == UI_WK_BUTTON && w->action == UI_ACTID_STOP) {
            g_stop_x1 = (int)w->x;
            g_stop_y1 = (int)w->y;
            g_stop_x2 = (int)w->x + (int)w->w - 1;
            g_stop_y2 = (int)w->y + (int)w->h - 1;
            return 1;
        }
    }
    return 0;
}

void UiRuntimeTask_Defaults(UiRuntimeTaskConfig *cfg, uint32_t (*now_ms)(void), uint8_t *picture, uint32_t picture_capacity)
{
    memset(cfg, 0, sizeof(*cfg));
    cfg->now_ms = now_ms;
    cfg->ui = &UI_CONFIG_DEFAULT;
    cfg->picture = picture;
    cfg->picture_capacity = picture_capacity;
    cfg->pin_order_period_ms = URT_PIN_ORDER_PERIOD_MS;
    cfg->pin_order_attempts = URT_PIN_ORDER_ATTEMPTS;
}

UiRuntimeTaskStatus UiRuntimeTask_Init(const UiRuntimeTaskConfig *cfg)
{
    g_running = 0;
    g_stop_found = 0;
    g_stop_pending = 0u;
    g_stop_requests = 0u;
    g_stop_held = 0;
    g_stop_held_reason = 0u;
    g_stop_delivered = 0u;
    g_stop_refused = 0u;
    if (cfg == NULL || cfg->now_ms == NULL || cfg->picture == NULL || cfg->picture_capacity == 0u) return URT_E_ARGS;
    g_cfg = *cfg;
    if (g_cfg.ui == NULL) g_cfg.ui = &UI_CONFIG_DEFAULT;
    g_stop_found = UiRuntimeTask_FindStop();
    if (!g_stop_found) return URT_E_CONFIG;
    if (!g_cfg.stop_touch_wired) return URT_E_NO_TOUCH;

    ui_pin_ports_t pin_ports;
    if (g_cfg.fram_bus != NULL) {
        FramI2c_Init(&g_fram, g_cfg.fram_bus);
        g_pin_adapter.fram = &g_fram;
        ui_pin_fram_ports(&pin_ports, &g_pin_adapter);
    } else {
        pin_ports.read = UiRuntimeTask_NoFramRead;
        pin_ports.write = UiRuntimeTask_NoFramWrite;
        pin_ports.context = NULL;
    }
    ui_pin_init(&g_pin, &pin_ports, URT_PIN_ITERATIONS, URT_PIN_MIN_DIGITS, URT_PIN_MAX_DIGITS);

    ui_runtime_ports_t ports;
    memset(&ports, 0, sizeof(ports));
    ports.spi_transact = g_cfg.spi_transact;
    ports.spi_context = g_cfg.spi_context;
    ports.send_stop = UiRuntimeTask_SendStop;
    ports.send_release = UiRuntimeTask_SendRelease;
    ports.send_jog = UiRuntimeTask_SendJog;
    ports.save_setting = UiRuntimeTask_SaveSetting;
    ports.context = NULL;
    ui_runtime_init(&g_rt, g_cfg.ui, &ports, &g_pin, g_cfg.picture, g_cfg.picture_capacity);
    /* the order that resets the PIN needs all three: the key, the F-RAM that keeps its counter and the link it arrives on */
    if (g_cfg.pin_order_key != NULL && g_cfg.fram_bus != NULL && g_cfg.spi_transact != NULL) {
        ui_pin_order_counter_t counter;
        g_pin_order_cell.fram = &g_fram;
        ui_pin_order_fram_counter(&counter, &g_pin_order_cell);
        ui_pin_order_init(&g_pin_order, g_cfg.spi_transact, g_cfg.spi_context, &g_rt.pin, &counter, g_cfg.pin_order_key, 1u, g_cfg.pin_order_period_ms, g_cfg.pin_order_attempts);
        ui_runtime_attach_pin_order(&g_rt, &g_pin_order);
    }
    g_running = 1;
    return URT_OK;
}

uint32_t UiRuntimeTask_Step(void)
{
    if (!g_running) return 0u;
    const uint32_t now = g_cfg.now_ms();
    if (g_cfg.inputs != NULL) {
        UiRuntimeInputs in;
        memset(&in, 0, sizeof(in));
        g_cfg.inputs(g_cfg.inputs_ctx, &in);
        ui_runtime_bus(&g_rt, now, in.bus_off, in.tx_errors, in.rx_errors);
        ui_runtime_estop(&g_rt, now, in.estop_latched);
        ui_runtime_motion(&g_rt, now, in.moving);
    }
    ui_runtime_poll(&g_rt, now);
    if (g_cfg.kick != NULL) g_cfg.kick();
    return URT_STEP_MS;
}

void UiRuntimeTask_Touch(void *ctx, uint8_t action, int down)
{
    (void)ctx;
    if (!g_running) return;
    const uint32_t now = g_cfg.now_ms();
    if (action < UI_ACT_COUNT) {
        ui_runtime_touch(&g_rt, now, (int)action, down);
    } else if (action >= UI_ACTID_NAV_DASHBOARD && action <= UI_ACTID_NAV_SETTINGS) {
        if (down) ui_runtime_navigate(&g_rt, now, (int)(action - UI_ACTID_NAV_DASHBOARD));
    } else if (action >= UI_ACTID_PIN_DIGIT_0 && action <= UI_ACTID_PIN_DIGIT_9) {
        if (down) ui_runtime_pad_digit(&g_rt, (int)(action - UI_ACTID_PIN_DIGIT_0));
    } else if (action == UI_ACTID_PIN_CLEAR) {
        if (down) ui_runtime_pad_clear(&g_rt);
    } else if (action == UI_ACTID_PIN_ENTER) {
        if (down) ui_runtime_pad_enter(&g_rt, now);
    }
    /* UI_ACTID_NAV_UNLOCK and any other id: nothing here (the lock screen is opened by the view-model) */
}

void UiRuntimeTask_TouchPoint(int x, int y, int pressed)
{
    if (!g_running || !pressed) return;
    if (x >= g_stop_x1 && x <= g_stop_x2 && y >= g_stop_y1 && y <= g_stop_y2) UiRuntimeTask_LeaveStop(UI_STOP_REASON_OPERATOR);
}

int UiRuntimeTask_TakeStop(uint8_t *reason)
{
    if (!g_stop_pending) return 0;
    if (reason != NULL) *reason = g_stop_reason;
    g_stop_pending = 0u;
    return 1;
}

int UiRuntimeTask_PumpStop(uint32_t now_ms)
{
    if (!g_running) return 0;
    if (!g_stop_held) {
        uint8_t reason = 0u;
        if (!UiRuntimeTask_TakeStop(&reason)) return 0;
        g_stop_held_reason = reason;
        g_stop_held = 1;
    }
    if (g_cfg.stop_sink == NULL || !g_cfg.stop_sink(g_cfg.stop_ctx, g_stop_held_reason, now_ms)) {
        g_stop_refused++; /* kept: offered again on the next pass */
        return 0;
    }
    g_stop_held = 0;
    g_stop_delivered++;
    return 1;
}

int UiRuntimeTask_StopHeld(void)
{
    return g_stop_held;
}

uint32_t UiRuntimeTask_StopDelivered(void)
{
    return g_stop_delivered;
}

uint32_t UiRuntimeTask_StopRefused(void)
{
    return g_stop_refused;
}

int UiRuntimeTask_Running(void)
{
    return g_running;
}

const ui_runtime_t *UiRuntimeTask_Runtime(void)
{
    return &g_rt;
}

uint32_t UiRuntimeTask_StopRequests(void)
{
    return g_stop_requests;
}

#endif /* HYDRA_UI_RUNTIME_CM7 */
