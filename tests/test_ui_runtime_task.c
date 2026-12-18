/* =============================================================================
 * HYDRA-UMC Firmware - tests/test_ui_runtime_task.c
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * Host test of the task of the interface of the CM7 (src/mcu_stm32h757/CM7/UiRuntimeTask.c) against doubles of the clock, the F-RAM bus, the link to the Jetson and the inputs of the
 * bus and of the brain: a configuration that is refused leaves the task not running (and the stop request path inert), the stop reaches the request on the button, on the touch
 * point inside it and not on anything else, the stop does not depend on the link, on the PIN or on the F-RAM, the inputs reach the view-model, the pad and the screens of the tabs
 * work, a PIN store without a bus accepts nothing, and the commands that are not the stop reach their ports. Evidence: simulator.
 *
 *   cc -std=c11 -Wall -Wextra -DHYDRA_UI_RUNTIME_CM7=1 -Isrc/mcu_stm32h757/CM7 -Isrc/mcu_stm32h757/CM4 -Isrc/ui_h757/core -o test_ui_runtime_task tests/test_ui_runtime_task.c
 *      src/mcu_stm32h757/CM7/UiRuntimeTask.c src/ui_h757/core/ui_runtime.c src/ui_h757/core/ui_core.c src/ui_h757/core/ui_link.c src/ui_h757/core/ui_pin.c src/ui_h757/core/ui_pin_order.c
 */
#include <stdio.h>
#include <string.h>

#include "UiRuntimeTask.h"
#include "ui_pin_fram.h"
#include "ui_screens.h"

static int failures = 0;
#define CHECK(cond, msg) do { if (!(cond)) { printf("  FAIL: %s (line %d)\n", (msg), __LINE__); failures++; } } while (0)

/* ---- the board doubles ---- */
static uint32_t clock_ms;
static uint32_t now(void) { return clock_ms; }

static uint8_t fram_memory[FRAM_I2C_SIZE];
static int fram_fail;
static int fram_transfer(void *context, uint8_t address7, const uint8_t *tx, uint32_t tx_length, uint8_t *rx, uint32_t rx_length, uint32_t timeout_ms)
{
    (void)context;
    (void)timeout_ms;
    if (fram_fail || address7 != FRAM_I2C_ADDRESS || tx_length < 2u) return 1;
    const uint32_t address = ((uint32_t)tx[0] << 8) | tx[1];
    if (rx_length != 0u) {
        if (address + rx_length > FRAM_I2C_SIZE) return 1;
        memcpy(rx, &fram_memory[address], rx_length);
        return 0;
    }
    if (address + (tx_length - 2u) > FRAM_I2C_SIZE) return 1;
    memcpy(&fram_memory[address], tx + 2, tx_length - 2u);
    return 0;
}
static const FramI2cBus_t fram_bus = {fram_transfer, NULL, NULL};

static int transacts;
static int32_t spi_transact(void *context, const uint8_t *request, uint32_t request_length, uint8_t *answer, uint32_t capacity, uint64_t now_ms)
{
    (void)context;
    (void)request;
    (void)request_length;
    (void)answer;
    (void)capacity;
    (void)now_ms;
    transacts++;
    return -1; /* nothing came back */
}

static UiRuntimeInputs inputs_now;
static int inputs_calls;
static void read_inputs(void *ctx, UiRuntimeInputs *in)
{
    (void)ctx;
    inputs_calls++;
    *in = inputs_now;
}

static int releases, jogs, settings, kicks;
static uint8_t last_jog, last_key, last_value;
static void send_release(void *ctx) { (void)ctx; releases++; }
static void send_jog(void *ctx, uint8_t action) { (void)ctx; jogs++; last_jog = action; }
static void save_setting(void *ctx, uint8_t key, uint8_t value) { (void)ctx; settings++; last_key = key; last_value = value; }
static void kick(void) { kicks++; }

static uint8_t picture[URT_PICTURE_BYTES];

static void reset_doubles(void)
{
    clock_ms = 0u;
    memset(fram_memory, 0xFF, sizeof(fram_memory));
    fram_fail = 0;
    transacts = 0;
    memset(&inputs_now, 0, sizeof(inputs_now));
    inputs_calls = 0;
    releases = jogs = settings = kicks = 0;
    last_jog = last_key = last_value = 0u;
}

static UiRuntimeTaskConfig full_config(void)
{
    UiRuntimeTaskConfig cfg;
    UiRuntimeTask_Defaults(&cfg, now, picture, sizeof(picture));
    cfg.fram_bus = &fram_bus;
    cfg.spi_transact = spi_transact;
    cfg.inputs = read_inputs;
    cfg.send_release = send_release;
    cfg.send_jog = send_jog;
    cfg.save_setting = save_setting;
    cfg.kick = kick;
    return cfg;
}

static void set_pin_1234(void)
{
    static const uint8_t salt[UI_PIN_SALT_BYTES] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
    FramI2c_t fram;
    ui_pin_fram_t adapter;
    ui_pin_ports_t ports;
    ui_pin_store_t store;
    FramI2c_Init(&fram, &fram_bus);
    adapter.fram = &fram;
    ui_pin_fram_ports(&ports, &adapter);
    ui_pin_init(&store, &ports, URT_PIN_ITERATIONS, URT_PIN_MIN_DIGITS, URT_PIN_MAX_DIGITS);
    CHECK(ui_pin_set(&store, "1234", salt) == UI_PIN_SET_OK, "the PIN of the test is stored");
}

static void press_digits(const char *digits)
{
    for (const char *c = digits; *c != '\0'; c++) {
        UiRuntimeTask_Touch(NULL, (uint8_t)(UI_ACTID_PIN_DIGIT_0 + (*c - '0')), 1);
        UiRuntimeTask_Touch(NULL, (uint8_t)(UI_ACTID_PIN_DIGIT_0 + (*c - '0')), 0);
    }
}

static void test_a_refused_configuration_leaves_the_task_not_running(void)
{
    reset_doubles();
    UiRuntimeTaskConfig cfg = full_config();
    CHECK(UiRuntimeTask_Init(NULL) == URT_E_ARGS, "no configuration");
    cfg.now_ms = NULL;
    CHECK(UiRuntimeTask_Init(&cfg) == URT_E_ARGS, "no clock");
    CHECK(!UiRuntimeTask_Running(), "not running after a refusal");
    cfg = full_config();
    cfg.picture = NULL;
    CHECK(UiRuntimeTask_Init(&cfg) == URT_E_ARGS, "no picture buffer");
    cfg = full_config();
    cfg.picture_capacity = 0u;
    CHECK(UiRuntimeTask_Init(&cfg) == URT_E_ARGS, "no picture capacity");
    CHECK(UiRuntimeTask_Step() == 0u, "a task that does not run sleeps for nothing");
    CHECK(kicks == 0 && inputs_calls == 0 && transacts == 0, "and touches nothing");
    UiRuntimeTask_Touch(NULL, UI_ACTID_STOP, 1);
    UiRuntimeTask_TouchPoint(1100, 650, 1);
    UiRuntimeTask_Touch(NULL, UI_ACTID_NEXT_LANGUAGE, 1);
    uint8_t reason = 0xAA;
    CHECK(!UiRuntimeTask_TakeStop(&reason) && reason == 0xAAu, "no stop request is left by a task that does not run");
    CHECK(UiRuntimeTask_StopRequests() == 0u, "and none is counted");
}

static void test_the_defaults(void)
{
    UiRuntimeTaskConfig cfg;
    memset(&cfg, 0x5A, sizeof(cfg));
    UiRuntimeTask_Defaults(&cfg, now, picture, 123u);
    CHECK(cfg.now_ms == now && cfg.picture == picture && cfg.picture_capacity == 123u, "the given pieces");
    CHECK(cfg.ui != NULL && cfg.ui->jetson_timeout_ms == UI_CONFIG_DEFAULT.jetson_timeout_ms && cfg.ui->pin_idle_ms == UI_CONFIG_DEFAULT.pin_idle_ms, "the default configuration of the view-model");
    CHECK(cfg.fram_bus == NULL && cfg.spi_transact == NULL && cfg.inputs == NULL && cfg.send_release == NULL && cfg.send_jog == NULL && cfg.save_setting == NULL && cfg.kick == NULL,
          "no optional piece");
    reset_doubles();
    cfg.ui = NULL;
    CHECK(UiRuntimeTask_Init(&cfg) == URT_OK, "a configuration without the view-model one takes the default");
    CHECK(UiRuntimeTask_Running(), "running");
    CHECK(UiRuntimeTask_Runtime()->core.cfg.jetson_timeout_ms == UI_CONFIG_DEFAULT.jetson_timeout_ms, "the default is the one in use");
}

static void test_the_stop_path(void)
{
    reset_doubles();
    UiRuntimeTaskConfig cfg = full_config();
    CHECK(UiRuntimeTask_Init(&cfg) == URT_OK, "starts");
    uint8_t reason = 0u;
    CHECK(!UiRuntimeTask_TakeStop(&reason), "no request at the start");
    /* the button, press */
    UiRuntimeTask_Touch(NULL, UI_ACTID_STOP, 1);
    CHECK(UiRuntimeTask_TakeStop(&reason) == 1 && reason == UI_STOP_REASON_OPERATOR, "a press of the button leaves the request with the reason of the operator");
    CHECK(UiRuntimeTask_TakeStop(&reason) == 0, "it is taken once");
    CHECK(UiRuntimeTask_TakeStop(NULL) == 0, "and a request that is taken without a place for the reason is still taken");
    UiRuntimeTask_Touch(NULL, UI_ACTID_STOP, 0);
    CHECK(UiRuntimeTask_TakeStop(&reason) == 0, "the release leaves nothing");
    CHECK(UiRuntimeTask_Runtime()->stops_sent == 1u, "the runtime counted one stop");
    /* the point of the controller, without the library */
    UiRuntimeTask_TouchPoint(1100, 650, 0);
    CHECK(!UiRuntimeTask_TakeStop(&reason), "a finger that is not pressing leaves nothing");
    UiRuntimeTask_TouchPoint(100, 100, 1);
    CHECK(!UiRuntimeTask_TakeStop(&reason), "a point outside the button leaves nothing");
    UiRuntimeTask_TouchPoint(991, 650, 1);
    UiRuntimeTask_TouchPoint(1100, 619, 1);
    UiRuntimeTask_TouchPoint(1265, 650, 1);
    UiRuntimeTask_TouchPoint(1100, 712, 1);
    CHECK(!UiRuntimeTask_TakeStop(&reason), "a point one pixel outside each edge leaves nothing");
    for (unsigned i = 0; i < 4u; i++) {
        static const int xs[4] = {992, 1263, 992, 1263};
        static const int ys[4] = {620, 620, 711, 711};
        UiRuntimeTask_TouchPoint(xs[i], ys[i], 1);
        CHECK(UiRuntimeTask_TakeStop(&reason) == 1 && reason == UI_STOP_REASON_OPERATOR, "each corner of the button leaves the request");
    }
    CHECK(UiRuntimeTask_StopRequests() == 5u, "the requests are counted: one of the button and four of the corners");
    /* the stop does not wait for anything: no pass of the task ran, the link was never asked, the F-RAM was never read */
    CHECK(transacts == 0 && inputs_calls == 0 && kicks == 0, "the stop needed no pass of the task");
}

static void test_the_stop_does_not_depend_on_the_link_the_pin_or_the_fram(void)
{
    reset_doubles();
    fram_fail = 1;
    UiRuntimeTaskConfig cfg = full_config();
    cfg.spi_transact = NULL;
    cfg.fram_bus = NULL;
    cfg.inputs = NULL;
    CHECK(UiRuntimeTask_Init(&cfg) == URT_OK, "starts with nothing but the clock and the buffer");
    uint8_t reason = 0u;
    UiRuntimeTask_Touch(NULL, UI_ACTID_STOP, 1);
    CHECK(UiRuntimeTask_TakeStop(&reason) == 1, "the stop is requested");
    clock_ms = 500000u;
    CHECK(UiRuntimeTask_Step() == URT_STEP_MS, "the passes go on");
    UiRuntimeTask_TouchPoint(1100, 650, 1);
    CHECK(UiRuntimeTask_TakeStop(&reason) == 1, "the stop is requested again after the grace of the start");
    /* with the operator PIN on and the panel locked the stop is still taken */
    UiRuntimeTaskConfig locked = full_config();
    ui_config_t ui = UI_CONFIG_DEFAULT;
    ui.operator_pin_enabled = 1u;
    locked.ui = &ui;
    CHECK(UiRuntimeTask_Init(&locked) == URT_OK, "starts with the PIN on");
    CHECK(ui_locked(&UiRuntimeTask_Runtime()->core), "the panel is locked");
    UiRuntimeTask_Touch(NULL, UI_ACTID_STOP, 1);
    CHECK(UiRuntimeTask_TakeStop(&reason) == 1, "the stop never asks for the PIN");
}

static void test_the_pass_feeds_the_view_model(void)
{
    reset_doubles();
    ui_config_t ui = UI_CONFIG_DEFAULT;
    ui.jetson_boot_grace_ms = 1000u;
    UiRuntimeTaskConfig cfg = full_config();
    cfg.ui = &ui;
    CHECK(UiRuntimeTask_Init(&cfg) == URT_OK, "starts");
    CHECK(UiRuntimeTask_Runtime()->core.link == UI_LINK_STARTING, "the link is starting");
    CHECK(UiRuntimeTask_Step() == URT_STEP_MS, "a pass sleeps for the step of the file");
    CHECK(inputs_calls == 1 && kicks == 1, "it read the inputs and refreshed the watchdog");
    CHECK(transacts >= 1, "the link was asked");
    clock_ms = 2000u;
    inputs_now.bus_off = 1;
    inputs_now.tx_errors = 130;
    inputs_now.rx_errors = 7;
    inputs_now.estop_latched = 1;
    inputs_now.moving = 1;
    (void)UiRuntimeTask_Step();
    const ui_state_t *core = &UiRuntimeTask_Runtime()->core;
    CHECK(core->link == UI_LINK_SILENT, "the Jetson that never answered is silent after the grace of the start");
    CHECK(core->can_off == 1u && core->can_tx == 130u && core->can_rx == 7u, "the bus news arrived");
    CHECK(core->latched == 1u, "the stop latched by the brain arrived");
    CHECK(core->moving == 1u, "the motion arrived");
    CHECK(core->mode == UI_MODE_STOPPED, "the panel shows the stop");
    inputs_now.estop_latched = 0;
    inputs_now.moving = 0;
    inputs_now.bus_off = 0;
    clock_ms = 2005u;
    (void)UiRuntimeTask_Step();
    CHECK(core->latched == 0u && core->moving == 0u && core->can_off == 0u, "and it goes away when the inputs say so");
}

static void test_a_task_without_a_link_runs_degraded_and_a_step_without_inputs_is_quiet(void)
{
    reset_doubles();
    ui_config_t ui = UI_CONFIG_DEFAULT;
    ui.jetson_boot_grace_ms = 1000u;
    UiRuntimeTaskConfig cfg = full_config();
    cfg.ui = &ui;
    cfg.spi_transact = NULL;
    cfg.inputs = NULL;
    cfg.kick = NULL;
    CHECK(UiRuntimeTask_Init(&cfg) == URT_OK, "starts without a link");
    clock_ms = 5000u;
    CHECK(UiRuntimeTask_Step() == URT_STEP_MS, "the pass runs");
    CHECK(UiRuntimeTask_Runtime()->core.mode == UI_MODE_DEGRADED, "the panel runs degraded once the grace of the start is over");
    CHECK(transacts == 0 && inputs_calls == 0 && kicks == 0, "nothing was called");
}

static void test_the_screens_and_the_commands_reach_their_ports(void)
{
    reset_doubles();
    ui_config_t ui = UI_CONFIG_DEFAULT;
    ui.jetson_boot_grace_ms = 1000u;
    ui.degraded_allow_motion = 1u;
    ui.degraded_allow_release = 1u;
    UiRuntimeTaskConfig cfg = full_config();
    cfg.ui = &ui;
    CHECK(UiRuntimeTask_Init(&cfg) == URT_OK, "starts");
    clock_ms = 2000u;
    (void)UiRuntimeTask_Step();
    const ui_state_t *core = &UiRuntimeTask_Runtime()->core;
    /* the tabs */
    UiRuntimeTask_Touch(NULL, UI_ACTID_NAV_CAMERA, 0);
    CHECK(core->screen == 0u, "the release of a tab changes nothing");
    UiRuntimeTask_Touch(NULL, UI_ACTID_NAV_CAMERA, 1);
    CHECK(core->screen == 2u, "the tab of the camera is the third screen");
    UiRuntimeTask_Touch(NULL, UI_ACTID_NAV_SETTINGS, 1);
    CHECK(core->screen == 7u, "the last tab is the eighth screen");
    UiRuntimeTask_Touch(NULL, UI_ACTID_NAV_UNLOCK, 1);
    CHECK(core->screen == 7u && settings == 0, "the id of the lock screen does nothing here");
    /* the settings */
    UiRuntimeTask_Touch(NULL, UI_ACTID_NEXT_LANGUAGE, 1);
    CHECK(settings == 1 && last_key == UI_SETTING_LANGUAGE && last_value == 1u, "the next language is saved");
    UiRuntimeTask_Touch(NULL, UI_ACTID_TOGGLE_LISTEN_ONLY, 1);
    CHECK(settings == 2 && last_key == UI_SETTING_LISTEN_ONLY && last_value == 1u, "listen only is saved");
    UiRuntimeTask_Touch(NULL, UI_ACTID_TOGGLE_LISTEN_ONLY, 0);
    /* the jog */
    UiRuntimeTask_Touch(NULL, UI_ACTID_JOG_X_PLUS, 1);
    CHECK(jogs == 0, "a jog is not sent while listen only is on");
    UiRuntimeTask_Touch(NULL, UI_ACTID_JOG_X_PLUS, 0);
    UiRuntimeTask_Touch(NULL, UI_ACTID_TOGGLE_LISTEN_ONLY, 1); /* hold to leave listen only */
    clock_ms = 2000u + ui.listen_off_hold_ms;
    (void)UiRuntimeTask_Step();
    UiRuntimeTask_Touch(NULL, UI_ACTID_TOGGLE_LISTEN_ONLY, 0);
    CHECK(core->listen_only == 0u && settings == 3 && last_value == 0u, "listen only is left after the hold and saved");
    UiRuntimeTask_Touch(NULL, UI_ACTID_JOG_ARM, 1);
    UiRuntimeTask_Touch(NULL, UI_ACTID_JOG_ARM, 0);
    UiRuntimeTask_Touch(NULL, UI_ACTID_JOG_X_PLUS, 1);
    CHECK(jogs == 1 && last_jog == UI_ACT_JOG_X_PLUS, "an armed jog is sent with its action");
    UiRuntimeTask_Touch(NULL, UI_ACTID_JOG_X_PLUS, 0);
    /* the release of the stop, after the hold */
    inputs_now.estop_latched = 1;
    clock_ms += 10u;
    (void)UiRuntimeTask_Step();
    UiRuntimeTask_Touch(NULL, UI_ACTID_RELEASE, 1);
    clock_ms += ui.release_hold_ms - 1u;
    (void)UiRuntimeTask_Step();
    CHECK(releases == 0, "not before the hold is over");
    clock_ms += 1u;
    (void)UiRuntimeTask_Step();
    CHECK(releases == 1, "after the hold the release is sent");
    UiRuntimeTask_Touch(NULL, UI_ACTID_RELEASE, 0);
    uint8_t reason = 0u;
    CHECK(!UiRuntimeTask_TakeStop(&reason), "none of this left a stop request");
    /* and a command whose port is not given is not sent and does not fail */
    UiRuntimeTaskConfig bare = full_config();
    bare.ui = &ui;
    bare.send_release = NULL;
    bare.send_jog = NULL;
    bare.save_setting = NULL;
    CHECK(UiRuntimeTask_Init(&bare) == URT_OK, "starts without the command ports");
    clock_ms = 2000u;
    inputs_now.estop_latched = 0;
    (void)UiRuntimeTask_Step();
    UiRuntimeTask_Touch(NULL, UI_ACTID_NEXT_LANGUAGE, 1);
    UiRuntimeTask_Touch(NULL, UI_ACTID_JOG_ARM, 1);
    UiRuntimeTask_Touch(NULL, UI_ACTID_JOG_X_PLUS, 1);
    CHECK(settings == 3 && jogs == 1, "no command went out");
}

static void test_the_pad_and_the_pin_store(void)
{
    reset_doubles();
    set_pin_1234();
    ui_config_t ui = UI_CONFIG_DEFAULT;
    ui.operator_pin_enabled = 1u;
    UiRuntimeTaskConfig cfg = full_config();
    cfg.ui = &ui;
    CHECK(UiRuntimeTask_Init(&cfg) == URT_OK, "starts");
    const ui_state_t *core = &UiRuntimeTask_Runtime()->core;
    CHECK(core->pin_unlocked == 0u, "the panel starts locked");
    press_digits("9999");
    UiRuntimeTask_Touch(NULL, UI_ACTID_PIN_ENTER, 1);
    CHECK(core->pin_unlocked == 0u && core->pin_failures == 1u, "a wrong PIN does not unlock and is counted");
    press_digits("12");
    UiRuntimeTask_Touch(NULL, UI_ACTID_PIN_CLEAR, 1);
    CHECK(UiRuntimeTask_Runtime()->pad_length == 0u, "clear wipes the digits");
    press_digits("123");
    UiRuntimeTask_Touch(NULL, UI_ACTID_PIN_ENTER, 0);
    CHECK(UiRuntimeTask_Runtime()->pad_length == 3u, "the release of enter does nothing");
    UiRuntimeTask_Touch(NULL, UI_ACTID_PIN_CLEAR, 0);
    CHECK(UiRuntimeTask_Runtime()->pad_length == 3u, "nor does the release of clear");
    press_digits("4");
    UiRuntimeTask_Touch(NULL, UI_ACTID_PIN_ENTER, 1);
    CHECK(core->pin_unlocked == 1u, "the right PIN unlocks");
    /* with the store over a bus that does not answer, nothing is accepted */
    UiRuntimeTaskConfig dead = full_config();
    dead.ui = &ui;
    fram_fail = 1;
    CHECK(UiRuntimeTask_Init(&dead) == URT_OK, "starts with a F-RAM that does not answer");
    press_digits("1234");
    UiRuntimeTask_Touch(NULL, UI_ACTID_PIN_ENTER, 1);
    CHECK(UiRuntimeTask_Runtime()->core.pin_unlocked == 0u, "the right digits are not accepted when the store cannot be read");
    /* and with no bus given at all */
    fram_fail = 0;
    UiRuntimeTaskConfig none = full_config();
    none.ui = &ui;
    none.fram_bus = NULL;
    CHECK(UiRuntimeTask_Init(&none) == URT_OK, "starts without a F-RAM bus");
    press_digits("1234");
    UiRuntimeTask_Touch(NULL, UI_ACTID_PIN_ENTER, 1);
    CHECK(UiRuntimeTask_Runtime()->core.pin_unlocked == 0u, "no bus means no PIN is accepted");
    /* the store of the task writes nothing without a bus */
    ui_pin_store_t probe = UiRuntimeTask_Runtime()->pin;
    CHECK(ui_pin_erase(&probe) != 0, "the store without a bus cannot write");
}

static void test_a_new_init_forgets_the_old_requests(void)
{
    reset_doubles();
    UiRuntimeTaskConfig cfg = full_config();
    CHECK(UiRuntimeTask_Init(&cfg) == URT_OK, "starts");
    UiRuntimeTask_Touch(NULL, UI_ACTID_STOP, 1);
    CHECK(UiRuntimeTask_StopRequests() == 1u, "one request");
    CHECK(UiRuntimeTask_Init(&cfg) == URT_OK, "starts again");
    uint8_t reason = 0u;
    CHECK(!UiRuntimeTask_TakeStop(&reason) && UiRuntimeTask_StopRequests() == 0u, "the new start has no request");
}

static void test_the_numbers_are_the_ones_of_the_screens(void)
{
    CHECK(UI_ACTID_STOP == (int)UI_ACT_STOP && UI_ACTID_NEXT_LANGUAGE == (int)UI_ACT_NEXT_LANGUAGE && UI_ACTID_TOGGLE_LISTEN_ONLY == (int)UI_ACT_TOGGLE_LISTEN_ONLY,
          "the ids of the screens that are actions of the view-model are the same numbers");
    CHECK((int)UI_ACT_COUNT == UI_ACTID_NAV_DASHBOARD, "and the ids of the tabs start where the actions end");
    CHECK(URT_PICTURE_BYTES >= 24576u, "the picture buffer holds the usual JPEG of the camera");
    CHECK(URT_STEP_MS > 0u, "the step is not zero");
}

int main(void)
{
    test_a_refused_configuration_leaves_the_task_not_running();
    test_the_defaults();
    test_the_stop_path();
    test_the_stop_does_not_depend_on_the_link_the_pin_or_the_fram();
    test_the_pass_feeds_the_view_model();
    test_a_task_without_a_link_runs_degraded_and_a_step_without_inputs_is_quiet();
    test_the_screens_and_the_commands_reach_their_ports();
    test_the_pad_and_the_pin_store();
    test_a_new_init_forgets_the_old_requests();
    test_the_numbers_are_the_ones_of_the_screens();
    if (failures != 0) {
        printf("test_ui_runtime_task: %d check(s) FAILED\n", failures);
        return 1;
    }
    printf("ui_runtime_task host logic tests passed\n");
    return 0;
}
