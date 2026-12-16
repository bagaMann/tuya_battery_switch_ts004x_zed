// Telink test doubles for a single host-side translation unit.
#pragma once
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdbool.h>

#include "include/app_utility.h"
#include "include/app_button.h"
#include "zigbee/zcl/zcl_custom_attr.h"
typedef uint8_t u8, status_t, nv_sts_t, zclAttrInfo_t, cluster_forAppCb_t;
typedef uint16_t u16;
#include "zigbee/zcl/zcl_onoffSwitchCfg.h"

enum { DEVICE_BUTTON_1, DEVICE_BUTTON_2, DEVICE_BUTTON_3, DEVICE_BUTTON_4,
       DEVICE_BUTTON_5, DEVICE_BUTTON_6, DEVICE_BUTTON_MAX };
enum { BUTTON1_GPIO, BUTTON2_GPIO, BUTTON3_GPIO, BUTTON4_6_GPIO, BUTTON5_GPIO, BUTTON6_GPIO, BUTTON4_GPIO };
enum { ZCL_CMD_ONOFF_OFF, ZCL_CMD_ONOFF_ON, ZCL_CMD_ONOFF_TOGGLE };
enum { ZCL_CMD_UP_OPEN, ZCL_CMD_DOWN_CLOSE, ZCL_CMD_STOP, ZCL_CMD_GO_TO_LIFT_PERCENTAGE = 5 };
enum { ZCL_CLUSTER_GEN_ON_OFF = 6, ZCL_CLUSTER_GEN_LEVEL_CONTROL = 8, ZCL_CLUSTER_GEN_SCENES = 5,
       ZCL_CLUSTER_LIGHTING_COLOR_CONTROL = 0x300, ZCL_CLUSTER_CLOSURES_WINDOW_COVERING = 0x102 };
enum { ZCL_CMD_LEVEL_MOVE_TO_LEVEL_WITH_ON_OFF, ZCL_CMD_LEVEL_MOVE_TO_LEVEL, ZCL_CMD_LEVEL_MOVE_WITH_ON_OFF,
       ZCL_CMD_LEVEL_MOVE, ZCL_CMD_LEVEL_STOP, ZCL_CMD_LEVEL_STEP };
enum { ZCL_CMD_LIGHT_COLOR_CONTROL_MOVE_TO_COLOR_TEMPERATURE, ZCL_CMD_LIGHT_COLOR_CONTROL_STOP_MOVE_STEP,
       ZCL_CMD_LIGHT_COLOR_CONTROL_STEP_COLOR_TEMPERATURE };
enum { FALSE = 0, ZCL_CMD_READ = 0, APS_STATUS_NO_SHORT_ADDRESS = 0xa9, APS_STATUS_SHORT_ADDR_REQUESTING = 0xb2, SUCCESS = 0, NO_TIMER_AVAIL = 1, TRUE = 1, APS_STATUS_SUCCESS = 0, APS_STATUS_NO_ACK = 0xa7,
       APS_LONG_DSTADDR_WITHEP = 3, APS_SHORT_GROUPADDR_NOEP = 1, APS_TX_OPT_ACK_TX = 4,
       HA_PROFILE_ID = 260, APS_GROUP_TABLE_NUM = 8, APS_BINDING_TABLE_NUM = 48,
       ZCL_STA_SUCCESS = 0, ZCL_FRAME_CLIENT_SERVER_DIR = 0, REJOIN_SECURITY = 1 };
typedef union { uint16_t shortAddr; uint8_t extAddr[8]; } tl_zb_addr_t;
typedef uint8_t extAddr_t[8];
typedef uint8_t moveToLvl_t, move_t, stop_t, step_t, colorCtrlMove2CTCmd_t, colorCtrlStopCmd_t,
                colorCtrlStepCTCmd_t, recallScene_t;
typedef struct { tl_zb_addr_t dstAddr; uint16_t profileId; uint8_t dstAddrMode, dstEp, txOptions; } epInfo_t;
typedef struct {
    tl_zb_addr_t dstAddr;
    uint8_t dstAddrMode, srcEndpoint, dstEndpoint, apsCnt, status;
    uint16_t clusterId;
} apsdeDataConf_t;
typedef struct {
    uint8_t used;
    uint16_t clusterId, groupAddr;
    uint8_t srcEp, dstAddrMode;
    struct { extAddr_t extAddr; uint8_t dstEp; } dstExtAddrInfo;
} aps_binding_entry_t;
#include "include/app_repeat_cmd.h"
#include "include/app_on_off.h"
#include "include/app_cover.h"

typedef struct {
    int used, isBusy;
    uint32_t timeout;
    int32_t (*cb)(void *);
} ev_timer_event_t;
static ev_timer_event_t timers[24];
static ev_timer_event_t *schedule(int32_t (*cb)(void *), uint32_t ms) {
    for (unsigned i = 0; i < 24; i++) {
        if (timers[i].used) continue;
        timers[i] = (ev_timer_event_t){1, 0, ms, cb};
        return &timers[i];
    }
    assert(false);
    return NULL;
}
static int cancel(ev_timer_event_t **t) {
    if (*t) (*t)->used = 0;
    *t = NULL;
    return SUCCESS;
}
#define TL_ZB_TIMER_SCHEDULE(cb,arg,ms) schedule(cb,ms)
#define TL_ZB_TIMER_CANCEL(t) cancel(t)
static uint64_t us;
#define ev_rtc_secondsGet() ((uint32_t)(us / 1000000))
static uint32_t clock_time(void) { return us * 16; }
static bool clock_time_exceed(uint32_t ref, uint32_t span) { return clock_time() - ref > span * 16; }
static struct { ev_timer_event_t *timerSetPollRateEvt, *timerBatteryEvt, *timerCheckSleepEvt, *timerLedEvt;
                bool ota, not_sleep, net_steer_start; } g_appCtx;
static struct { uint8_t switchActions[6], switchType[6]; } device_settings;
static struct { uint8_t coverPosition; } g_zcl_onOffCfgAttrs[6];
static struct { ev_timer_event_t *timerClearFindBindFlagEvt;
                bool addrCoordinatorSet; extAddr_t extAddrCoordinator; } fb, *findbind = &fb;
static uint8_t device_button_model = DEVICE_BUTTON_6;
static aps_binding_entry_t bindings[APS_BINDING_TABLE_NUM];
static bool joined, factoryNew, groupMember;
static int pressedPin, rejoins, leds, findBinds, resets, reboots, reports, lastAction, polls;
static uint32_t sleepDuration, pollWindow;
#define drv_gpio_read(n) ((n) != pressedPin)
#define zb_isDeviceJoinedNwk() joined
#define zb_isDeviceFactoryNew() factoryNew
#define bdb_isIdle() true
#define zb_rejoinSecModeSet(m) assert((m)==REJOIN_SECURITY)
#define zb_rejoinReq(...) (++rejoins)
#define app_findBindStart(i) (++findBinds)
#define light_on() ((void)0)
#define light_blink_stop() ((void)0)
#define light_blink_start(a,b,c) do { if ((b)==30) leds++; else if ((b)==80) flashes=(a); } while(0)
#define zb_resetDevice() (++reboots)
#define zb_factoryReset() (++resets)
#define batteryCb(arg) (++reports)
int32_t net_steer_start_offCb(void *a) { return -1; }
void app_setPollRate(uint32_t t, uint8_t r) { polls++; pollWindow = t; }
typedef struct { unsigned value; } zcl_msInputAttr_t;
static zcl_msInputAttr_t ms[6];
#define zcl_msInputAttrsGet() ms
#define app_forcedReport(ep,cl,id) (lastAction=ms[(ep)-1].value)
enum { COLOR_MOVE_UP = 0, COLOR_MOVE_DOWN = 1, LEVEL_MOVE_UP = 0, LEVEL_MOVE_DOWN = 1 };
#define app_scene_send(ep) (lastAction=300)
#define app_step_level(ep,d) (lastAction=310+(d))
#define app_move_to_level(ep,d) (lastAction=320+(d))
#define app_stop_level(ep) (lastAction=330)
#define app_color_move_to_temp(ep,d) (lastAction=340+(d))
#define app_color_step_temp(ep,d) (lastAction=350+(d))
#define app_color_stop_step(ep) (lastAction=360)
#define TL_SETSTRUCTCONTENT(val,fill) memset(&(val),(fill),sizeof(val))
#define ZB_64BIT_ADDR_CMP(x,y) (memcmp(x,y,8)==0)
#define aps_group_list_get(ct,g) do { *(ct)=groupMember; (g)[0]=77; } while(0)
#define aps_group_search(gr,ep) (groupMember && (gr)==77)
#define bindTblEntryGet() bindings
static int count, rejected, sequence;
static int flashes;
static struct { apsdeDataConf_t ack; uint8_t cmd, len, position; uint32_t at; } tx[32];
#define ZCL_SEQ_NUM sequence++
static status_t zcl_sendCmdWithApsCounter(uint8_t ep, epInfo_t *dst, uint16_t cluster, uint8_t cmd,
        int specific, int direction, int disableDefault, int manuf, int seq, uint8_t len,
        uint8_t *payload, uint8_t *counter) {
    if (!specific) assert(cmd==ZCL_CMD_READ && len==2 && !payload[0] && !payload[1]);
    assert(count < 32 && joined && dst->profileId == HA_PROFILE_ID);
    assert(dst->txOptions == (dst->dstAddrMode == APS_LONG_DSTADDR_WITHEP ? APS_TX_OPT_ACK_TX : 0));
    if (rejected) { rejected--; return 0x89; }
    *counter = count + 1;
    tx[count].ack = (apsdeDataConf_t){dst->dstAddr, dst->dstAddrMode, ep, dst->dstEp, *counter, 0, cluster};
    tx[count].cmd = cmd;
    tx[count].position = *payload;
    tx[count].len = len;
    tx[count++].at = us;
    return SUCCESS;
}

#define PM_ENABLE 1
#include "include/app_pm.h"
enum { PM_WAKEUP_LEVEL_LOW = 0, PM_WAKEUP_SRC_PAD = 1, PM_WAKEUP_SRC_TIMER = 2,
       PM_SLEEP_MODE_DEEP_WITH_RETENTION = 3 };
typedef struct { int gpio, level; } drv_pm_pinCfg_t;
#define drv_pm_wakeupPinConfig(p,n) assert((n)==7)
#define drv_pm_wakeupPinLevelChange(p,n) assert((n)==7)
#define drv_pm_lowPowerEnter() (sleepDuration=1)
#define tl_stackBusy() false
#define zb_isTaskDone() true
#define apsCleanToStopSecondClock() ((void)0)
#define drv_disable_irq() 0
#define rf_paShutDown() ((void)0)
#define drv_restore_irq(r) ((void)(r))
static void drv_pm_longSleep(int mode, int src, uint32_t ms) {
    assert(mode==PM_SLEEP_MODE_DEEP_WITH_RETENTION && src==(PM_WAKEUP_SRC_PAD|PM_WAKEUP_SRC_TIMER));
    sleepDuration = ms;
}
