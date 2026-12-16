// cc -std=c11 -Itests/host -Isrc tests/host/test_remote.c -o /tmp/test_remote
#include "app_button.c"
#include "app_repeat_cmd.c"
#include "app_bound.c"
#include "app_on_off.c"
#include "app_cover.c"
#include "app_pm.c"

static void init(void) {
    memset(lastDirect, 0, sizeof(lastDirect));
    flashes = 0;
    memset(timers, 0, sizeof(timers));
    memset(bindings, 0, sizeof(bindings));
    memset(&g_appCtx, 0, sizeof(g_appCtx));
    memset(&fb, 0, sizeof(fb));
    submitTimer = timerRepeatCmdNumClearEvt = pendingExpiryEvt = NULL;
    timerClearSleepEvt = timerFactoryResetEvt = timerButtonFindBindEvt = NULL;
    buttonFindBindFlag = factory_reset = factoryNew = groupMember = false;
    count = rejected = rejoins = leds = resets = reboots = reports = polls = findBinds = 0;
    lastAction = pressedPin = -1;
    joined = true;
    us = 0;
    app_reset_repeat_cmd();
    button_init();
    for (int i = 0; i < 6; i++) {
        device_settings.switchActions[i] = ZCL_SWITCH_ACTION_TOGGLE;
        device_settings.switchType[i] = i ? ZCL_CUSTOM_SWITCH_TYPE_COVER+i-1 : ZCL_SWITCH_TYPE_TOGGLE;
        g_zcl_onOffCfgAttrs[i].coverPosition = 75;
        bindings[i] = (aps_binding_entry_t){.used=1, .srcEp=i+1,
            .clusterId=i ? ZCL_CLUSTER_CLOSURES_WINDOW_COVERING : ZCL_CLUSTER_GEN_ON_OFF,
            .dstAddrMode=APS_LONG_DSTADDR_WITHEP, .dstExtAddrInfo={{23}, 2}};
    }
}

static void run(int ep, int milliseconds) {
    pressedPin = ep-1;
    while (milliseconds--) {
        for (int tick = 0; tick < 10; tick++) {
            button_handler();
            us += 100;
        }
        for (int i = 0; i < 24; i++) {
            ev_timer_event_t *t = &timers[i];
            if (t->used && !--t->timeout) {
                t->isBusy = 1;
                int32_t next = t->cb(NULL);
                t->isBusy = 0;
                if (next < 0) t->used = 0;
                else { assert(next > 0); t->timeout = next; }
            }
        }
    }
}

static void clicks(int ep, int n) {
    while (n--) { run(ep, 80); run(0, 100); }
    run(0, 300);
}

static void test_gestures(void) {
    const uint8_t expected[] = {2, 0, 0, 1, 2, 5};
    for (int ep = 1; ep <= 6; ep++) {
        init();
        run(ep, 100);
        assert(leds==1 && count==1 && tx[0].cmd==expected[ep-1]);
        assert(tx[0].at==1400 && tx[0].ack.srcEndpoint==ep);
        if (ep==6) assert(tx[0].len==1 && tx[0].position==25);
        run(0, 600);
        assert(count==1 && !button_idle());
    }
    init(); clicks(2, 1); clicks(2, 1);
    assert(count==2 && tx[0].cmd==0 && tx[1].cmd==1);
    init(); clicks(3, 2);
    assert(count==2 && tx[0].cmd==0 && tx[1].cmd==2);
    init(); run(4, 700);
    assert(count==1 && tx[0].cmd==1 && !button_idle());
    run(0, 10);
    assert(count==2 && tx[1].cmd==2);
    init(); run(5, 800); run(0, 400);
    assert(count==1 && tx[0].cmd==2);
    init(); run(1, 80); run(0, 260); run(1, 10);
    assert(count==2);
    init(); device_settings.switchType[0]=ZCL_SWITCH_TYPE_MOMENTARY;
    device_settings.switchActions[0]=ZCL_SWITCH_ACTION_OFF_ON;
    clicks(1,1);
    assert(count==2 && tx[0].cmd==1 && tx[1].cmd==0);
    init(); device_settings.switchType[0]=ZCL_SWITCH_TYPE_MULTIFUNCTION;
    clicks(1, 3); assert(lastAction==ACTION_TRIPLE);
    run(1, 501); assert(lastAction==ACTION_TRIPLE);
    run(1, 5); assert(lastAction==ACTION_HOLD);
    run(0, 10); assert(lastAction==ACTION_RELEASE);
    init(); device_settings.switchType[0]=ZCL_CUSTOM_SWITCH_TYPE_LEVEL_MOVE_UP;
    clicks(1, 1); assert(count==1 && tx[0].cmd==1);
    clicks(1, 2); assert(count==1 && lastAction==310);
    run(1, 600); assert(lastAction==320);
    run(0, 10); assert(lastAction==330);
    init(); device_settings.switchType[0]=ZCL_CUSTOM_SWITCH_TYPE_COLOR_TEMP_MOVE_DOWN;
    clicks(1, 1); assert(lastAction==351);
    run(1, 600); assert(lastAction==341);
    run(0, 10); assert(lastAction==360);
    init(); device_settings.switchType[0]=ZCL_CUSTOM_SWITCH_TYPE_SCENE;
    run(1, 10); assert(lastAction==300);
    init(); clicks(3, 4); assert(reports==1 && pollWindow==20000);
    run(3, 550); assert(findBinds==1 && count==2);
    init(); clicks(1, 5); run(1, 550); assert(resets==1);
    init(); clicks(1, 10); assert(reboots==1);
    puts("PASS gestures: EP1-6, holds, multi-click, scenes, service sequences");
}

static void test_rejoin(void) {
    init(); joined=false;
    run(1, 100); run(0, 600);
    assert(rejoins==1 && !count && button_command_pending());
    joined=true; run(0, 400);
    assert(count==1 && tx[0].cmd==2 && !button_command_pending());
    init(); joined=false;
    clicks(3, 1); clicks(5, 1); joined=true; run(0, 10);
    assert(rejoins==1 && count==1 && tx[0].cmd==2 && tx[0].ack.srcEndpoint==5);
    init(); joined=false;
    clicks(1, 1); run(0, 3100); joined=true; run(0, 100);
    assert(!count && !button_command_pending());
    init(); joined=false; factoryNew=true;
    clicks(1, 1); assert(!rejoins && !button_command_pending());
    init(); joined=false;
    clicks(3, 1); factoryNew=true; run(0, 1);
    assert(!button_command_pending());
    init(); device_settings.switchType[0]=ZCL_SWITCH_TYPE_MOMENTARY; joined=false;
    run(1, 3500); joined=true; run(0, 100);
    assert(!count && !button_command_pending());
    puts("PASS rejoin: one send, Stop supersedes, expiry, unpaired and leave");
}

static void test_aps(void) {
    init(); clicks(1, 1);
    tx[0].ack.status=APS_STATUS_NO_ACK;
    app_bound_confirm(&tx[0].ack);
    assert(count==1 && !repeat_cmd_num);
    init(); rejected=1; run(1, 5);
    assert(count==0 && repeat_cmd_num==1);
    run(1, 70); assert(count==1 && tx[0].cmd==2);
    app_bound_confirm(&tx[0].ack); assert(!repeat_cmd_num);
    init(); rejected=2; clicks(1, 1); assert(!repeat_cmd_num && count==0);
    init(); clicks(3, 1); run(5, 10);
    assert(count==2 && tx[1].cmd==2 && repeat_cmd_num==1);
    tx[0].ack.status=APS_STATUS_NO_ACK;
    app_bound_confirm(&tx[0].ack); assert(count==2 && repeat_cmd_num==1);
    tx[1].ack.status=APS_STATUS_NO_ACK;
    app_bound_confirm(&tx[1].ack); assert(count==3 && tx[2].cmd==2);
    app_bound_confirm(&tx[1].ack); assert(repeat_cmd_num==1);
    app_bound_confirm(&tx[2].ack); assert(!repeat_cmd_num);
    init(); groupMember=true;
    bindings[0].dstAddrMode=APS_SHORT_GROUPADDR_NOEP; bindings[0].groupAddr=77;
    clicks(1, 1); assert(count==1 && !repeat_cmd_num);
    init(); fb.addrCoordinatorSet=true; fb.extAddrCoordinator[0]=42;
    bindings[6]=bindings[0]; bindings[0].dstExtAddrInfo.extAddr[0]=42;
    clicks(1, 1); assert(count==2 && tx[0].ack.dstAddr.extAddr[0]==23);
    puts("PASS APS: lost ACK, rejected frame, stale ACK, Stop, group, coordinator last");
}

static void test_idle_delivery(void) {
    init(); us=7200000000ULL;
    run(1,10);
    assert(count==1 && tx[0].len==2 && !tx[0].cmd);
    app_bound_confirm(&tx[0].ack);
    assert(count==2 && tx[1].cmd==2 && !tx[1].len);
    app_bound_confirm(&tx[0].ack);
    assert(repeat_cmd_num==1);
    tx[1].ack.status=APS_STATUS_NO_ACK;
    app_bound_confirm(&tx[1].ack);
    run(0,500); assert(count==2 && !repeat_cmd_num && flashes==2);
    run(1,10); assert(count==3 && tx[2].cmd==2);
    init(); us=7200000000ULL; run(1,10); run(0,230);
    assert(count==2 && tx[1].cmd==2);
    app_bound_confirm(&tx[0].ack); assert(count==2 && repeat_cmd_num==1);
    init(); us=7200000000ULL; run(3,10); run(0,10); run(5,10); run(0,300);
    assert(count==2 && tx[0].len==2 && tx[1].cmd==ZCL_CMD_STOP);
    app_bound_confirm(&tx[0].ack); assert(count==2);
    init(); run(1,10);
    tx[0].ack.status=APS_STATUS_SHORT_ADDR_REQUESTING;
    app_bound_confirm(&tx[0].ack); run(0,350);
    assert(count==2 && tx[1].cmd==2);
    tx[1].ack.status=APS_STATUS_NO_SHORT_ADDRESS;
    app_bound_confirm(&tx[1].ack); run(0,350);
    assert(count==2 && !repeat_cmd_num && flashes==3);
    init(); us=7200000000ULL; run(1,10); joined=false; run(0,350);
    assert(rejoins==1 && count==1);
    joined=true; run(0,100); assert(count==2 && tx[1].cmd==2);
    init(); us=7200000000ULL; run(1,10); joined=false; run(0,3200);
    joined=true; run(0,100); assert(count==1 && flashes==3 && !repeat_cmd_num);
    puts("PASS idle: probe ACK/timeout, late ACK, priority Stop, address resolution, LED");
}

static void test_sleep(void) {
    init();
    ev_timer_event_t battery={.timeout=TIMEOUT_4HOUR}, parent={.timeout=TIMEOUT_30MIN};
    g_appCtx.timerBatteryEvt=&battery; g_appCtx.timerCheckSleepEvt=&parent;
    app_lowPowerEnter(); assert(sleepDuration==1800000);
    pressedPin=0; sleepDuration=0; app_lowPowerEnter(); assert(!sleepDuration);
    pressedPin=-1;
    parent.timeout=4000; app_lowPowerEnter(); assert(sleepDuration==4000);
    battery.timeout=300; app_lowPowerEnter(); assert(sleepDuration==300);
    check_sleepCb(NULL); assert(polls==1 && pollWindow==3000);
    g_appCtx.ota=true; check_sleepCb(NULL); assert(polls==1);
    app_lowPowerEnter(); assert(sleepDuration==1);
    g_appCtx.ota=false;
    clicks(1, 1); g_appCtx.not_sleep=false;
    app_lowPowerEnter(); assert(sleepDuration==1 && repeat_cmd_num==1);
    app_bound_confirm(&tx[0].ack);
    app_lowPowerEnter(); assert(sleepDuration==300);
    puts("PASS sleep: timer selection, poll window, OTA and pending APS");
}

int main(void) {
    test_gestures();
    test_rejoin();
    test_aps();
    test_idle_delivery();
    test_sleep();
    return 0;
}
