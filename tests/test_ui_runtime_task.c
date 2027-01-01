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
#include "ui_pin_order_fram.h"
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
    cfg.stop_touch_wired = 1;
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

static void test_the_counter_of_the_order_survives_a_cut(void)
{
    FramI2c_t fram;
    ui_pin_order_fram_t cell;
    ui_pin_order_counter_t counter;
    uint32_t value = 99u;
    reset_doubles();
    FramI2c_Init(&fram, &fram_bus);
    cell.fram = &fram;
    ui_pin_order_fram_counter(&counter, &cell);
    CHECK(UI_PIN_ORDER_FRAM_BASE + 2u * UI_PIN_ORDER_CELL_BYTES == UI_PIN_FRAM_BASE, "the cell ends where the slots of the PIN begin");
    CHECK(counter.load(counter.context, &value) == 0 && value == 0u, "a chip never written holds 0");
    memset(fram_memory, 0x00, sizeof(fram_memory));
    CHECK(counter.load(counter.context, &value) == 0 && value == 0u, "so does an erased one");
    CHECK(counter.save(counter.context, 5u) == 0 && counter.load(counter.context, &value) == 0 && value == 5u, "a saved counter is read back");
    CHECK(counter.save(counter.context, 9u) == 0 && counter.load(counter.context, &value) == 0 && value == 9u, "the next one goes to the other record");
    fram_memory[UI_PIN_ORDER_FRAM_BASE + UI_PIN_ORDER_CELL_BYTES + 4u] ^= 0x01u; /* the record of 9, cut half way */
    CHECK(counter.load(counter.context, &value) == 0 && value == 5u, "a damaged record leaves the older one");
    CHECK(counter.save(counter.context, 9u) == 0 && counter.load(counter.context, &value) == 0 && value == 9u, "and the save goes over the damaged one");
    CHECK(counter.save(counter.context, 12u) == 0 && counter.load(counter.context, &value) == 0 && value == 12u, "then over the older one");
    memset(&fram_memory[UI_PIN_ORDER_FRAM_BASE], 0x5A, 2u * UI_PIN_ORDER_CELL_BYTES);
    CHECK(counter.load(counter.context, &value) != 0 && counter.save(counter.context, 13u) != 0, "two records of rubbish are an error, and nothing is written over them");
    fram_fail = 1;
    CHECK(counter.load(counter.context, &value) != 0 && counter.save(counter.context, 13u) != 0, "a chip that does not answer is an error");
}

static void test_the_order_is_asked_for_only_with_its_three_pieces(void)
{
    static const uint8_t key[UI_PIN_ORDER_KEY_BYTES] = {1};
    reset_doubles();
    UiRuntimeTaskConfig cfg = full_config();
    CHECK(cfg.pin_order_key == NULL && cfg.pin_order_period_ms == URT_PIN_ORDER_PERIOD_MS && cfg.pin_order_attempts == URT_PIN_ORDER_ATTEMPTS, "no key as it ships");
    CHECK(UiRuntimeTask_Init(&cfg) == URT_OK && UiRuntimeTask_Runtime()->pin_order == NULL, "without a key no order is asked for");
    cfg.pin_order_key = key;
    cfg.fram_bus = NULL;
    CHECK(UiRuntimeTask_Init(&cfg) == URT_OK && UiRuntimeTask_Runtime()->pin_order == NULL, "nor without the F-RAM");
    cfg.fram_bus = &fram_bus;
    cfg.spi_transact = NULL;
    CHECK(UiRuntimeTask_Init(&cfg) == URT_OK && UiRuntimeTask_Runtime()->pin_order == NULL, "nor without the link");
    cfg.spi_transact = spi_transact;
    CHECK(UiRuntimeTask_Init(&cfg) == URT_OK && UiRuntimeTask_Runtime()->pin_order != NULL, "with the three it is");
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
    CHECK(cfg.stop_touch_wired == 0, "no touch is taken for granted");
    CHECK(UiRuntimeTask_Init(&cfg) == URT_E_NO_TOUCH && !UiRuntimeTask_Running() && UiRuntimeTask_Step() == 0u, "without a touch controller the task does not run");
    cfg.stop_touch_wired = 1;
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

/* ---- the stack side of the stop: the sink double stands for the emitter of Common/estop_link.h ---- */
static int sink_calls, sink_accept, sink_taken;
static uint8_t sink_reason, sink_reasons[8];
static uint32_t sink_now;
static void *sink_seen_ctx;
static int stop_sink(void *ctx, uint8_t reason, uint32_t now_ms)
{
    sink_seen_ctx = ctx;
    sink_calls++;
    sink_reason = reason;
    sink_now = now_ms;
    if (!sink_accept) return 0;
    if (sink_taken < 8) sink_reasons[sink_taken] = reason;
    sink_taken++;
    return 1;
}

static void reset_sink(int accept)
{
    sink_calls = sink_taken = 0;
    sink_accept = accept;
    sink_reason = 0u;
    sink_now = 0u;
    sink_seen_ctx = NULL;
    memset(sink_reasons, 0, sizeof(sink_reasons));
}

static void test_the_stack_side_hands_the_request_to_the_sink_once(void)
{
    static int marker;
    reset_doubles();
    reset_sink(1);
    UiRuntimeTaskConfig cfg = full_config();
    cfg.stop_sink = stop_sink;
    cfg.stop_ctx = &marker;
    CHECK(UiRuntimeTask_Init(&cfg) == URT_OK, "starts");
    CHECK(UiRuntimeTask_PumpStop(10u) == 0 && sink_calls == 0, "no request: the sink is not called");
    UiRuntimeTask_Touch(NULL, UI_ACTID_STOP, 1);
    CHECK(UiRuntimeTask_PumpStop(11u) == 1, "the request goes to the sink in the same pass");
    CHECK(sink_calls == 1 && sink_taken == 1 && sink_reason == UI_STOP_REASON_OPERATOR && sink_now == 11u && sink_seen_ctx == &marker, "with its reason, the time and the context");
    CHECK(!UiRuntimeTask_StopHeld() && UiRuntimeTask_StopDelivered() == 1u && UiRuntimeTask_StopRefused() == 0u, "nothing is held and one was delivered");
    CHECK(UiRuntimeTask_PumpStop(12u) == 0 && sink_calls == 1, "the same request is not offered twice");
}

static void test_a_request_is_kept_until_the_sink_takes_it(void)
{
    reset_doubles();
    reset_sink(0);
    UiRuntimeTaskConfig cfg = full_config();
    cfg.stop_sink = stop_sink;
    CHECK(UiRuntimeTask_Init(&cfg) == URT_OK, "starts");
    UiRuntimeTask_Touch(NULL, UI_ACTID_STOP, 1);
    for (uint32_t pass = 1u; pass <= 5u; pass++) CHECK(UiRuntimeTask_PumpStop(pass) == 0, "a sink that refuses takes nothing");
    CHECK(UiRuntimeTask_StopHeld() && sink_calls == 5 && UiRuntimeTask_StopRefused() == 5u && UiRuntimeTask_StopDelivered() == 0u, "the request is offered on every pass and kept");
    /* a second touch while the first is held: it waits behind it */
    UiRuntimeTask_Touch(NULL, UI_ACTID_STOP, 1);
    sink_accept = 1;
    CHECK(UiRuntimeTask_PumpStop(6u) == 1 && sink_taken == 1 && !UiRuntimeTask_StopHeld(), "the held request goes as soon as the sink takes it");
    CHECK(UiRuntimeTask_PumpStop(7u) == 1 && sink_taken == 2, "and the touch that came meanwhile goes on the next pass");
    CHECK(UiRuntimeTask_PumpStop(8u) == 0 && UiRuntimeTask_StopDelivered() == 2u, "then nothing is left");
    CHECK(sink_reasons[0] == UI_STOP_REASON_OPERATOR && sink_reasons[1] == UI_STOP_REASON_OPERATOR, "both with the reason of the operator");
}

static void test_without_a_sink_the_request_is_never_lost_nor_sent(void)
{
    reset_doubles();
    UiRuntimeTaskConfig cfg = full_config();
    CHECK(UiRuntimeTask_Init(&cfg) == URT_OK, "starts with no sink");
    UiRuntimeTask_TouchPoint(1, 1, 1);
    CHECK(UiRuntimeTask_StopRequests() == 0u && UiRuntimeTask_PumpStop(1u) == 0 && !UiRuntimeTask_StopHeld(), "a touch outside the button leaves nothing");
    const ui_widget_t *stop = NULL;
    for (unsigned i = 0; i < UI_GLOBAL_WIDGET_COUNT; i++) {
        if (ui_global_widgets[i].kind == UI_WK_BUTTON && ui_global_widgets[i].action == UI_ACTID_STOP) stop = &ui_global_widgets[i];
    }
    CHECK(stop != NULL, "the STOP button is in the table");
    if (stop == NULL) return;
    UiRuntimeTask_TouchPoint((int)stop->x + 1, (int)stop->y + 1, 1);
    CHECK(UiRuntimeTask_PumpStop(2u) == 0 && UiRuntimeTask_StopHeld() && UiRuntimeTask_StopRefused() == 1u, "no sink: the request is held and counted");
    CHECK(UiRuntimeTask_PumpStop(3u) == 0 && UiRuntimeTask_StopHeld() && UiRuntimeTask_StopRefused() == 2u, "and kept on the next pass");
}

static void test_the_stack_side_does_not_depend_on_the_link_the_pin_or_the_pass(void)
{
    reset_doubles();
    reset_sink(1);
    fram_fail = 1;
    UiRuntimeTaskConfig cfg = full_config();
    cfg.stop_sink = stop_sink;
    CHECK(UiRuntimeTask_Init(&cfg) == URT_OK, "starts with a dead F-RAM and a link that never answers");
    press_digits("99");
    UiRuntimeTask_Touch(NULL, UI_ACTID_STOP, 1);
    const int calls_before = transacts;
    CHECK(UiRuntimeTask_PumpStop(100u) == 1 && sink_taken == 1, "the stop reaches the sink with no pass of the task in between");
    CHECK(transacts == calls_before, "and without one exchange with the Jetson");
    clock_ms = 5000u; /* the panel is degraded by now; the stop is the same */
    (void)UiRuntimeTask_Step();
    UiRuntimeTask_Touch(NULL, UI_ACTID_STOP, 1);
    CHECK(UiRuntimeTask_PumpStop(5001u) == 1 && sink_taken == 2, "also with the panel degraded");
}

static void test_a_task_that_does_not_run_pumps_nothing(void)
{
    reset_doubles();
    reset_sink(1);
    UiRuntimeTaskConfig cfg = full_config();
    cfg.stop_sink = stop_sink;
    cfg.picture = NULL;
    CHECK(UiRuntimeTask_Init(&cfg) == URT_E_ARGS, "refused");
    CHECK(UiRuntimeTask_PumpStop(1u) == 0 && sink_calls == 0, "a task that does not run offers nothing");
    CHECK(!UiRuntimeTask_StopHeld() && UiRuntimeTask_StopDelivered() == 0u && UiRuntimeTask_StopRefused() == 0u, "and keeps nothing");
}

static void test_a_new_init_forgets_a_held_request(void)
{
    reset_doubles();
    reset_sink(0);
    UiRuntimeTaskConfig cfg = full_config();
    cfg.stop_sink = stop_sink;
    CHECK(UiRuntimeTask_Init(&cfg) == URT_OK, "starts");
    UiRuntimeTask_Touch(NULL, UI_ACTID_STOP, 1);
    (void)UiRuntimeTask_PumpStop(1u);
    CHECK(UiRuntimeTask_StopHeld(), "held");
    CHECK(UiRuntimeTask_Init(&cfg) == URT_OK && !UiRuntimeTask_StopHeld() && UiRuntimeTask_StopRefused() == 0u, "a new start has nothing held");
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
    test_the_stack_side_hands_the_request_to_the_sink_once();
    test_a_request_is_kept_until_the_sink_takes_it();
    test_without_a_sink_the_request_is_never_lost_nor_sent();
    test_the_stack_side_does_not_depend_on_the_link_the_pin_or_the_pass();
    test_a_task_that_does_not_run_pumps_nothing();
    test_a_new_init_forgets_a_held_request();
    test_the_numbers_are_the_ones_of_the_screens();
    test_the_counter_of_the_order_survives_a_cut();
    test_the_order_is_asked_for_only_with_its_three_pieces();
    if (failures != 0) {
        printf("test_ui_runtime_task: %d check(s) FAILED\n", failures);
        return 1;
    }
    printf("ui_runtime_task host logic tests passed\n");
    return 0;
}
