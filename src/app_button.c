#include "app_main.h"

#ifndef DEBOUNCE_BUTTON
#define DEBOUNCE_BUTTON         16      /* number of polls for debounce                 */
#endif
#define FR_COUNTER_MAX          5      /* number for factory reset                     */
#define BATTERY_COUNTER         4
#define RESET_DEVICE_COUNTER    10

typedef struct {
    bool        service;
    bool        pressed;
    bool        hold;
    uint8_t     counter;
    uint8_t     debounce;
    uint8_t     mode;
    uint32_t    released_time;
    uint32_t    hold_time;
    uint32_t    gpio;
    bool        dir_up;
    bool        momentarySent;
} app_button_t;

static ev_timer_event_t *timerClearSleepEvt = NULL;
static ev_timer_event_t *timerFactoryResetEvt = NULL;
static ev_timer_event_t *timerButtonFindBindEvt = NULL;
static app_button_t app_button[DEVICE_BUTTON_MAX];
static bool buttonFindBindFlag = false;
static bool factory_reset = false;

static int32_t clearSleepCb(void *args) {

    APP_DEBUG(DEBUG_PM_EN, "clearSleepCb\r\n");

    if ((!g_appCtx.timerSetPollRateEvt || !g_appCtx.timerSetPollRateEvt->used || g_appCtx.timerSetPollRateEvt->isBusy) &&
            !g_appCtx.ota && !buttonFindBindFlag && !factory_reset) {
        g_appCtx.not_sleep = false;
    }

    timerClearSleepEvt = NULL;
    return -1;
}

static void clearSleepTimer() {
    if (timerClearSleepEvt) {
        TL_ZB_TIMER_CANCEL(&timerClearSleepEvt);
    }
    timerClearSleepEvt = TL_ZB_TIMER_SCHEDULE(clearSleepCb, NULL, TIMEOUT_100MS);
}

static void button_factory_reset_start() {

    APP_DEBUG(DEBUG_BUTTON_EN, "button_factory_reset_start\r\n");

    factory_reset = false;

    button_cancel_command();
    findbind->addrCoordinatorSet = false;
    zb_factoryReset();

    g_appCtx.net_steer_start = true;
    TL_ZB_TIMER_SCHEDULE(net_steer_start_offCb, NULL, TIMEOUT_1p5MIN);
    light_blink_stop();
    light_blink_start(90, 30, 750);
    app_setPollRate(TIMEOUT_2MIN, 3);
}

static int32_t factoryResetCb(void *args) {

    APP_DEBUG(DEBUG_BUTTON_EN, "factoryResetCb\r\n");

    if (!g_appCtx.ota) g_appCtx.not_sleep = false;

    factory_reset = false;

    timerFactoryResetEvt = NULL;
    return -1;
}

static int32_t clearButtonFindBindFlagCb(void *args) {

    APP_DEBUG(DEBUG_BUTTON_EN, "clearButtonFindBindFlagCb\r\n");
    clearSleepTimer();
    buttonFindBindFlag = false;
    timerButtonFindBindEvt = NULL;
    return -1;
}

// Store only an action that has not yet been submitted to the stack.
// Never replay a transmitted Toggle, even if its APS acknowledgement was lost.
typedef enum {
    KEY_ONOFF, KEY_SCENE, KEY_COVER, KEY_COVER_ALTERNATE, KEY_REPORT,
    KEY_LEVEL_MOVE, KEY_LEVEL_STEP, KEY_LEVEL_STOP,
    KEY_COLOR_MOVE, KEY_COLOR_STEP, KEY_COLOR_STOP
} key_action_t;

typedef struct {
    key_action_t action;
    uint8_t index;
    uint8_t value;
    uint8_t position;
} key_command_t;

static key_command_t pendingCommand;
static ev_timer_event_t *pendingExpiryEvt;

static void sendCommand(key_command_t cmd) {
    uint8_t ep = cmd.index + 1;
    app_button_t *button = &app_button[cmd.index];
    switch (cmd.action) {
        case KEY_ONOFF:
            if (button->mode == ZCL_SWITCH_TYPE_MOMENTARY && button->pressed) {
                button->momentarySent = true;
            }
            app_cmdOnOff(ep, cmd.value);
            break;
        case KEY_SCENE: app_scene_send(ep); break;
        case KEY_COVER: app_cover_send(ep, cmd.value, cmd.position); break;
        case KEY_COVER_ALTERNATE:
            app_cover_send(ep, button->dir_up ? ZCL_CMD_DOWN_CLOSE : ZCL_CMD_UP_OPEN, 0);
            button->dir_up = !button->dir_up;
            break;
        case KEY_REPORT: {
            zcl_msInputAttr_t *attrs = zcl_msInputAttrsGet();
            attrs[cmd.index].value = cmd.value;
            app_forcedReport(ep, ZCL_CLUSTER_GEN_MULTISTATE_INPUT_BASIC, ZCL_MULTISTATE_INPUT_ATTRID_PRESENT_VALUE);
            break;
        }
        case KEY_LEVEL_MOVE: app_move_to_level(ep, cmd.value); break;
        case KEY_LEVEL_STEP: app_step_level(ep, cmd.value); break;
        case KEY_LEVEL_STOP: app_stop_level(ep); break;
        case KEY_COLOR_MOVE: app_color_move_to_temp(ep, cmd.value); break;
        case KEY_COLOR_STEP: app_color_step_temp(ep, cmd.value); break;
        case KEY_COLOR_STOP: app_color_stop_step(ep); break;
    }
}

bool button_command_pending(void) {
    return pendingExpiryEvt != NULL;
}

void button_cancel_command(void) {
    if (pendingExpiryEvt) {
        TL_ZB_TIMER_CANCEL(&pendingExpiryEvt);
        pendingExpiryEvt = NULL;
    }
}

static int32_t expireCommandCb(void *args) {
    pendingExpiryEvt = NULL;
    if (!g_appCtx.ota) light_blink_start(3, 80, 140);
    return -1;
}

static void buttonCommand(uint8_t index, key_action_t action, uint8_t value) {
    key_command_t cmd = {action, index, value, 0};
    if (action == KEY_COVER && value == ZCL_CMD_GO_TO_LIFT_PERCENTAGE) {
        cmd.position = ZCL_COVER_POSITION_MAX - g_zcl_onOffCfgAttrs[index].coverPosition;
    }
    bool recovering = button_command_pending();
    button_cancel_command();
    if (zb_isDeviceJoinedNwk()) {
        sendCommand(cmd);
    } else if (!zb_isDeviceFactoryNew()) {
        // A newer command (especially Stop on another endpoint) supersedes a
        // pending movement. Keep the expiry timer running during retention.
        pendingCommand = cmd;
        pendingExpiryEvt = TL_ZB_TIMER_SCHEDULE(expireCommandCb, NULL, TIMEOUT_3SEC);
        if (!recovering) {
            zb_rejoinSecModeSet(REJOIN_SECURITY);
            zb_rejoinReq(zb_apsChannelMaskGet(), g_bdbAttrs.scanDuration);
            app_setPollRate(TIMEOUT_20SEC, 1);
        }
    }
}

static void serviceClicks(uint8_t count) {
    button_cancel_command();
    if (count == BATTERY_COUNTER) {
        buttonFindBindFlag = true;
        light_blink_stop();
        light_blink_start(1, 2000, 1);
        batteryCb(NULL);
        app_setPollRate(TIMEOUT_20SEC, 5);
        if (timerButtonFindBindEvt) TL_ZB_TIMER_CANCEL(&timerButtonFindBindEvt);
        timerButtonFindBindEvt = TL_ZB_TIMER_SCHEDULE(clearButtonFindBindFlagCb, NULL, TIMEOUT_3SEC);
    } else if (count == RESET_DEVICE_COUNTER) {
        zb_resetDevice();
    } else if (count >= FR_COUNTER_MAX) {
        g_appCtx.not_sleep = true;
        factory_reset = true;
        light_blink_stop();
        light_on();
        if (timerFactoryResetEvt) TL_ZB_TIMER_CANCEL(&timerFactoryResetEvt);
        timerFactoryResetEvt = TL_ZB_TIMER_SCHEDULE(factoryResetCb, NULL, TIMEOUT_3SEC);
    }
}

static void onOffAction(uint8_t i, bool release) {
    uint8_t cmd;
    switch (device_settings.switchActions[i]) {
        case ZCL_SWITCH_ACTION_TOGGLE: cmd = ZCL_CMD_ONOFF_TOGGLE; break;
        case ZCL_SWITCH_ACTION_ON_OFF: cmd = release ? ZCL_CMD_ONOFF_ON : ZCL_CMD_ONOFF_OFF; break;
        default: cmd = release ? ZCL_CMD_ONOFF_OFF : ZCL_CMD_ONOFF_ON; break;
    }
    buttonCommand(i, KEY_ONOFF, cmd);
}

// The first click is immediate for direct controls. A second cover click
// stops an already started movement. Do not send a second start on hold.
static void pressAction(uint8_t i) {
    app_button_t *button = &app_button[i];
    uint8_t mode = button->mode;
    if (button->counter == ACTION_DOUBLE && mode >= ZCL_CUSTOM_SWITCH_TYPE_COVER &&
        mode < ZCL_CUSTOM_SWITCH_TYPE_MAXNUM && mode != ZCL_CUSTOM_SWITCH_TYPE_COVER_STOP) {
        buttonCommand(i, KEY_COVER, ZCL_CMD_STOP);
    }
    if (button->counter != ACTION_SINGLE) return;

    switch (mode) {
        case ZCL_SWITCH_TYPE_TOGGLE:
        case ZCL_SWITCH_TYPE_MOMENTARY: onOffAction(i, false); break;
        case ZCL_CUSTOM_SWITCH_TYPE_SCENE: buttonCommand(i, KEY_SCENE, 0); break;
        case ZCL_CUSTOM_SWITCH_TYPE_COVER: buttonCommand(i, KEY_COVER_ALTERNATE, 0); break;
        case ZCL_CUSTOM_SWITCH_TYPE_COVER_OPEN: buttonCommand(i, KEY_COVER, ZCL_CMD_UP_OPEN); break;
        case ZCL_CUSTOM_SWITCH_TYPE_COVER_CLOSE: buttonCommand(i, KEY_COVER, ZCL_CMD_DOWN_CLOSE); break;
        case ZCL_CUSTOM_SWITCH_TYPE_COVER_STOP: buttonCommand(i, KEY_COVER, ZCL_CMD_STOP); break;
        case ZCL_CUSTOM_SWITCH_TYPE_COVER_POSITION: buttonCommand(i, KEY_COVER, ZCL_CMD_GO_TO_LIFT_PERCENTAGE); break;
    }
}

static void finishClicks(uint8_t i) {
    app_button_t *button = &app_button[i];
    uint8_t count = button->counter;
    uint8_t mode = button->mode;
    button->counter = 0;
    if (count >= BATTERY_COUNTER) {
        serviceClicks(count);
    } else if (mode == ZCL_SWITCH_TYPE_MULTIFUNCTION) {
        buttonCommand(i, KEY_REPORT, count);
    } else if (count == ACTION_SINGLE) {
        switch (mode) {
            case ZCL_CUSTOM_SWITCH_TYPE_LEVEL_MOVE: buttonCommand(i, KEY_ONOFF, ZCL_CMD_ONOFF_TOGGLE); break;
            case ZCL_CUSTOM_SWITCH_TYPE_LEVEL_MOVE_UP: buttonCommand(i, KEY_ONOFF, ZCL_CMD_ONOFF_ON); break;
            case ZCL_CUSTOM_SWITCH_TYPE_LEVEL_MOVE_DOWN: buttonCommand(i, KEY_ONOFF, ZCL_CMD_ONOFF_OFF); break;
            case ZCL_CUSTOM_SWITCH_TYPE_COLOR_TEMP_MOVE_UP: buttonCommand(i, KEY_COLOR_STEP, COLOR_MOVE_UP); break;
            case ZCL_CUSTOM_SWITCH_TYPE_COLOR_TEMP_MOVE_DOWN: buttonCommand(i, KEY_COLOR_STEP, COLOR_MOVE_DOWN); break;
        }
    } else if (count == ACTION_DOUBLE) {
        if (mode == ZCL_CUSTOM_SWITCH_TYPE_LEVEL_MOVE_UP) buttonCommand(i, KEY_LEVEL_STEP, LEVEL_MOVE_UP);
        if (mode == ZCL_CUSTOM_SWITCH_TYPE_LEVEL_MOVE_DOWN) buttonCommand(i, KEY_LEVEL_STEP, LEVEL_MOVE_DOWN);
    }
    if (!repeat_cmd_num) clearSleepTimer();
}

static void holdAction(uint8_t i) {
    app_button_t *button = &app_button[i];
    uint8_t mode = button->mode;
    button->hold = true;
    button->counter = 0;
    if (button->service && buttonFindBindFlag) {
        buttonFindBindFlag = false;
        if (timerButtonFindBindEvt) TL_ZB_TIMER_CANCEL(&timerButtonFindBindEvt);
        app_findBindStart(i);
        button->service = true;
    } else if (button->service && factory_reset) {
        if (timerFactoryResetEvt) TL_ZB_TIMER_CANCEL(&timerFactoryResetEvt);
        button_factory_reset_start();
        button->service = true;
    } else if (button->service) {
        // The arming window expired while the key was pressed.
    } else if (mode == ZCL_SWITCH_TYPE_MULTIFUNCTION) {
        buttonCommand(i, KEY_REPORT, ACTION_HOLD);
    } else if (mode >= ZCL_CUSTOM_SWITCH_TYPE_LEVEL_MOVE && mode <= ZCL_CUSTOM_SWITCH_TYPE_LEVEL_MOVE_DOWN) {
        if (mode == ZCL_CUSTOM_SWITCH_TYPE_LEVEL_MOVE) button->dir_up = !button->dir_up;
        bool up = mode == ZCL_CUSTOM_SWITCH_TYPE_LEVEL_MOVE ? button->dir_up : mode == ZCL_CUSTOM_SWITCH_TYPE_LEVEL_MOVE_UP;
        buttonCommand(i, KEY_LEVEL_MOVE, up ? LEVEL_MOVE_UP : LEVEL_MOVE_DOWN);
    } else if (mode >= ZCL_CUSTOM_SWITCH_TYPE_COLOR_TEMP_MOVE && mode <= ZCL_CUSTOM_SWITCH_TYPE_COLOR_TEMP_MOVE_DOWN) {
        if (mode == ZCL_CUSTOM_SWITCH_TYPE_COLOR_TEMP_MOVE) button->dir_up = !button->dir_up;
        bool up = mode == ZCL_CUSTOM_SWITCH_TYPE_COLOR_TEMP_MOVE ? button->dir_up : mode == ZCL_CUSTOM_SWITCH_TYPE_COLOR_TEMP_MOVE_UP;
        buttonCommand(i, KEY_COLOR_MOVE, up ? COLOR_MOVE_UP : COLOR_MOVE_DOWN);
    }
    if (!repeat_cmd_num) clearSleepTimer();
}

static void releaseAction(uint8_t i) {
    app_button_t *button = &app_button[i];
    button->pressed = false;
    button->released_time = clock_time();
    g_appCtx.not_sleep = true;
    if (button->service && !button->hold) {
        button->service = false;
        pressAction(i);
    }
    if (button->service) {
        button->service = false;
        button->hold = false;
        button->counter = 0;
        clearSleepTimer();
        return;
    }
    if (button->mode == ZCL_SWITCH_TYPE_MOMENTARY && (button->counter == 1 || button->hold)) {
        // A Toggle on release must never outlive a lost or expired press.
        if (device_settings.switchActions[i] == ZCL_SWITCH_ACTION_TOGGLE && !button->momentarySent) {
            if (button_command_pending() && pendingCommand.index == i) button_cancel_command();
        } else {
            onOffAction(i, true);
        }
    }
    if (!button->hold) return;

    switch (button->mode) {
        case ZCL_SWITCH_TYPE_MULTIFUNCTION: buttonCommand(i, KEY_REPORT, ACTION_RELEASE); break;
        case ZCL_CUSTOM_SWITCH_TYPE_LEVEL_MOVE:
        case ZCL_CUSTOM_SWITCH_TYPE_LEVEL_MOVE_UP:
        case ZCL_CUSTOM_SWITCH_TYPE_LEVEL_MOVE_DOWN: buttonCommand(i, KEY_LEVEL_STOP, 0); break;
        case ZCL_CUSTOM_SWITCH_TYPE_COLOR_TEMP_MOVE:
        case ZCL_CUSTOM_SWITCH_TYPE_COLOR_TEMP_MOVE_UP:
        case ZCL_CUSTOM_SWITCH_TYPE_COLOR_TEMP_MOVE_DOWN: buttonCommand(i, KEY_COLOR_STOP, 0); break;
        case ZCL_CUSTOM_SWITCH_TYPE_COVER_OPEN:
        case ZCL_CUSTOM_SWITCH_TYPE_COVER_CLOSE: buttonCommand(i, KEY_COVER, ZCL_CMD_STOP); break;
    }
    button->hold = false;
    if (!repeat_cmd_num) clearSleepTimer();
}

static void readButton(uint8_t i) {
    app_button_t *button = &app_button[i];
    if (!button->pressed && button->counter && button->debounce == 1 &&
        clock_time_exceed(button->released_time, TIMEOUT_TICK_250MS)) {
        finishClicks(i);
    }

    if (!drv_gpio_read(button->gpio)) {
        if (button->debounce < DEBOUNCE_BUTTON) button->debounce++;
        if (button->debounce != DEBOUNCE_BUTTON) return;
        if (!button->pressed) {
            button->pressed = true;
            button->momentarySent = false;
            button->hold_time = clock_time();
            if (!button->counter) button->mode = device_settings.switchType[i];
            if (button->counter < 255) button->counter++;
            g_appCtx.not_sleep = true;
            button_clear_sleep();
            light_blink_start(1, 30, 1);
            // The hold following a completed service sequence must not move a motor.
            button->service = buttonFindBindFlag || factory_reset;
            if (!button->service) pressAction(i);
        } else if (!button->hold && button->counter == 1 &&
                   clock_time_exceed(button->hold_time, TIMEOUT_TICK_500MS)) {
            holdAction(i);
        }
    } else if (button->debounce > 1) {
        button->debounce--;
        if (button->debounce == 1 && button->pressed) releaseAction(i);
    }
}

void button_handler(void) {
    for (uint8_t i = 0; i <= device_button_model; i++) readButton(i);

    if (button_command_pending()) {
        if (zb_isDeviceFactoryNew()) {
            button_cancel_command();
        } else if (zb_isDeviceJoinedNwk() && bdb_isIdle()) {
            button_cancel_command();
            sendCommand(pendingCommand);
            if (!repeat_cmd_num) clearSleepTimer();
        }
    }
}

// The SDK arms wakeup on the opposite GPIO level. A press that arrived
// between the last scan and arming must be handled before going to sleep.
bool button_pin_changed(void) {
    for (uint8_t i = 0; i <= device_button_model; i++) {
        if ((!drv_gpio_read(app_button[i].gpio)) != app_button[i].pressed) return true;
    }
    return false;
}

bool button_idle(void) {
    app_button_t *button = NULL;
    for (uint8_t i = 0; i < (device_button_model + 1); i++) {
        button = &app_button[i];
        if ((button->debounce != 1 && button->debounce != DEBOUNCE_BUTTON) ||
                (button->pressed && !button->hold) || button->counter || factory_reset || buttonFindBindFlag) {
            return true;
        }
    }
    return false;
}

void button_clear_sleep() {
    if (timerClearSleepEvt) TL_ZB_TIMER_CANCEL(&timerClearSleepEvt);
}

void button_init(void) {
    button_cancel_command();
    memset(app_button, 0, sizeof(app_button));
    app_button[0].gpio = BUTTON1_GPIO;
    if (device_button_model == DEVICE_BUTTON_2) {
        app_button[1].gpio = BUTTON3_GPIO;
        app_button[2].gpio = BUTTON2_GPIO;
    } else {
        app_button[1].gpio = BUTTON2_GPIO;
        app_button[2].gpio = BUTTON3_GPIO;
    }
    if (device_button_model == DEVICE_BUTTON_6) {
        app_button[3].gpio = BUTTON4_6_GPIO;
        app_button[4].gpio = BUTTON5_GPIO;
        app_button[5].gpio = BUTTON6_GPIO;
    } else {
        app_button[3].gpio = BUTTON4_GPIO;
    }
    for (uint8_t i = 0; i < DEVICE_BUTTON_MAX; i++) {
        app_button[i].debounce = 1;
    }
}

void clearButtonSleepTimer(void) {
    if (!g_appCtx.timerSetPollRateEvt && !g_appCtx.ota && !buttonFindBindFlag && !factory_reset) {
        g_appCtx.not_sleep = false;
    }
}
