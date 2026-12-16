#include "app_main.h"

// Direct On/Off and Window Covering commands share the same delivery rules.
// A retry after local queue rejection is different from a missing ACK.
static ev_timer_event_t *submitTimer;
static uint32_t lastDirect[DEVICE_BUTTON_MAX];
#define IDLE_SECONDS 600u
#define PROBE_TICKS 4   // 50 ms ticks. Never wait indefinitely for a read ACK.
#define ADDRESS_TICKS 6

static void signalFailure(repeat_cmd_t *entry, bool noAck) {
    if (!entry->coordinator && !g_appCtx.ota) {
        light_blink_start(noAck ? 2 : 3, 80, 140);
    }
}

static void complete(repeat_cmd_t *entry) {
    entry->used = false;
    if (repeat_cmd_num) repeat_cmd_num--;
}

static status_t sendFrame(uint8_t ep, epInfo_t *dst, uint16_t cluster, uint8_t cmd,
                          uint8_t position, uint8_t *counter) {
    uint8_t length = (cluster == ZCL_CLUSTER_CLOSURES_WINDOW_COVERING &&
                      cmd == ZCL_CMD_GO_TO_LIFT_PERCENTAGE) ? 1 : 0;
    return zcl_sendCmdWithApsCounter(ep, dst, cluster, cmd, TRUE, ZCL_FRAME_CLIENT_SERVER_DIR,
                                    TRUE, 0, ZCL_SEQ_NUM, length, &position, counter);
}

static int32_t resubmitCb(void *args);

static bool deferSubmit(repeat_cmd_t *entry, uint8_t ticks) {
    if (!submitTimer) submitTimer = TL_ZB_TIMER_SCHEDULE(resubmitCb, NULL, TIMEOUT_50MS);
    if (!submitTimer) return false;
    entry->waitTicks = ticks;
    entry->submitPending = true;
    return true;
}

static void submit(repeat_cmd_t *entry) {
    epInfo_t dst;
    TL_SETSTRUCTCONTENT(dst, 0);
    dst.profileId = HA_PROFILE_ID;
    dst.dstAddrMode = entry->dstAddrMode;
    dst.dstEp = entry->dstEp;
    dst.dstAddr = entry->dstAddr;
    dst.txOptions = APS_TX_OPT_ACK_TX;
    entry->submitPending = false;
    if (entry->probing) {
        // Global Read Attributes 0x0000 (OnOff or WindowCoveringType).
        // Only the probe is in flight. Its ACK is not an actuator command ACK.
        uint8_t attr[2] = {0, 0};
        status_t probe = zcl_sendCmdWithApsCounter(entry->srcEp, &dst, entry->clId,
            ZCL_CMD_READ, FALSE, ZCL_FRAME_CLIENT_SERVER_DIR, TRUE, 0, ZCL_SEQ_NUM,
            sizeof(attr), attr, &entry->apsCounter);
        if (probe == ZCL_STA_SUCCESS && deferSubmit(entry, PROBE_TICKS)) return;
        entry->probing = false;
        if (probe != ZCL_STA_SUCCESS && deferSubmit(entry, 1)) return;
    }
    status_t status = sendFrame(entry->srcEp, &dst, entry->clId, entry->cmdId,
                                entry->coverPosition, &entry->apsCounter);
    APP_DEBUG(DEBUG_REPEAT_EN, "direct: ep %d cluster %x cmd %d status %x aps %d\r\n",
              entry->srcEp, entry->clId, entry->cmdId, status, entry->apsCounter);
    if (status == ZCL_STA_SUCCESS) return;

    if (!entry->retried && deferSubmit(entry, 1)) {
        entry->retried = true;
        return;
    }
    signalFailure(entry, false);
    complete(entry);
}

static int32_t resubmitCb(void *args) {
    bool again = false;
    bool rejoinRequested = false;
    for (uint8_t i = 0; i < REPEAT_CMD_NUM; i++) {
        repeat_cmd_t *entry = app_repeat_entry(i);
        if (!entry->used || !entry->submitPending) continue;
        if (--entry->waitTicks) {
            again = true;
            continue;
        }
        entry->probing = false;
        // The parent can disappear between the read and the actual command.
        // Keep only unsent work while the stack performs a secure rejoin.
        if (zb_isDeviceFactoryNew() || button_command_pending()) {
            complete(entry);
        } else if (zb_isDeviceJoinedNwk()) {
            submit(entry);
            if (entry->used && entry->submitPending) again = true;
        } else if (entry->recoveryTicks < 56) {
            if (!entry->recoveryTicks && !rejoinRequested && bdb_isIdle()) {
                zb_rejoinSecModeSet(REJOIN_SECURITY);
                zb_rejoinReq(zb_apsChannelMaskGet(), g_bdbAttrs.scanDuration);
                rejoinRequested = true;
            }
            entry->recoveryTicks++;
            entry->waitTicks = 1;
            again = true;
        } else {
            signalFailure(entry, false);
            complete(entry);
        }
    }
    if (again) return TIMEOUT_50MS;
    submitTimer = NULL;
    if (!repeat_cmd_num) clearButtonSleepTimer();
    return -1;
}

void app_bound_confirm(apsdeDataConf_t *confirm) {
    if (confirm->dstAddrMode != APS_LONG_DSTADDR_WITHEP) return;
    repeat_cmd_t *entry = app_find_repeat_cmd(confirm->clusterId, confirm->srcEndpoint,
        confirm->dstEndpoint, confirm->dstAddrMode, (tl_zb_addr_t *)&confirm->dstAddr);
    if (!entry || entry->apsCounter != confirm->apsCnt) return;
    if (entry->probing) {
        if (confirm->status == APS_STATUS_SUCCESS && zb_isDeviceJoinedNwk() && !button_command_pending()) {
            entry->probing = false;
            submit(entry);
        }
        return;
    }
    if (entry->submitPending) return;

    // These address resolution errors precede delivery, unlike NO_ACK.
    if (!entry->retried && (confirm->status == APS_STATUS_NO_SHORT_ADDRESS ||
        confirm->status == APS_STATUS_SHORT_ADDR_REQUESTING) && deferSubmit(entry, ADDRESS_TICKS)) {
        entry->retried = true;
        return;
    }

    // APS already retries the original frame. A new Toggle could undo it.
    bool toggle = entry->clId == ZCL_CLUSTER_GEN_ON_OFF && entry->cmdId == ZCL_CMD_ONOFF_TOGGLE;
    if (confirm->status != APS_STATUS_SUCCESS && !toggle && !entry->retried && zb_isDeviceJoinedNwk()) {
        entry->retried = true;
        submit(entry);
    } else {
        if (confirm->status != APS_STATUS_SUCCESS) signalFailure(entry, confirm->status == APS_STATUS_NO_ACK);
        complete(entry);
    }
}

static void sendDirect(uint8_t ep, uint16_t cluster, uint8_t command, uint8_t position,
                       const aps_binding_entry_t *binding, bool coordinator, bool probe) {
    uint8_t dstEp = binding->dstExtAddrInfo.dstEp;
    tl_zb_addr_t address;
    memcpy(address.extAddr, binding->dstExtAddrInfo.extAddr, sizeof(address.extAddr));

    // A newer command to the same actuator supersedes the older application
    // retry, including Stop from a different button. Ignore stale confirms.
    repeat_cmd_t *entry = app_find_repeat_cmd(cluster, 0, dstEp, APS_LONG_DSTADDR_WITHEP, &address);
    if (!entry) {
        entry = app_add_repeat_cmd(cluster, ep, dstEp, APS_LONG_DSTADDR_WITHEP, address, command, NULL);
    }
    if (entry) {
        entry->srcEp = ep;
        entry->cmdId = command;
        entry->coverPosition = position;
        entry->retried = false;
        entry->recoveryTicks = 0;
        entry->coordinator = coordinator;
        entry->probing = probe && !coordinator;
        submit(entry);
    } else {
        // The application table is full. Still let APS deliver the command.
        epInfo_t dst;
        TL_SETSTRUCTCONTENT(dst, 0);
        dst.profileId = HA_PROFILE_ID;
        dst.dstAddrMode = APS_LONG_DSTADDR_WITHEP;
        dst.dstAddr = address;
        dst.dstEp = dstEp;
        dst.txOptions = APS_TX_OPT_ACK_TX;
        uint8_t counter;
        sendFrame(ep, &dst, cluster, command, position, &counter);
    }
}

static void sendGroup(uint8_t ep, uint16_t cluster, uint8_t cmd, uint8_t position, uint16_t group) {
    epInfo_t dst;
    TL_SETSTRUCTCONTENT(dst, 0);
    dst.profileId = HA_PROFILE_ID;
    dst.dstAddrMode = APS_SHORT_GROUPADDR_NOEP;
    dst.dstAddr.shortAddr = group;
    uint8_t counter;
    sendFrame(ep, &dst, cluster, cmd, position, &counter);
}

void app_send_bound(uint8_t ep, uint16_t cluster, uint8_t cmd, uint8_t position) {
    uint16_t groups[APS_GROUP_TABLE_NUM];
    uint8_t groupCount = 0;
    aps_group_list_get(&groupCount, groups);
    for (uint8_t i = 0; i < groupCount; i++) {
        if (aps_group_search(groups[i], ep)) sendGroup(ep, cluster, cmd, position, groups[i]);
    }

    // RTC advances across deep retention, unlike the short hardware tick.
    uint32_t now = ev_rtc_secondsGet();
    bool probe = ep && ep <= DEVICE_BUTTON_MAX && now - lastDirect[ep - 1] >= IDLE_SECONDS &&
        device_settings.switchType[ep - 1] != ZCL_SWITCH_TYPE_MOMENTARY &&
        !(cluster == ZCL_CLUSTER_CLOSURES_WINDOW_COVERING && cmd == ZCL_CMD_STOP);
    if (ep && ep <= DEVICE_BUTTON_MAX) lastDirect[ep - 1] = now;

    // Deliver to real targets before sending optional action events to Z2M.
    const aps_binding_entry_t *bindTable = bindTblEntryGet();
    for (uint8_t pass = 0; pass < 2; pass++) {
        for (uint8_t i = 0; i < APS_BINDING_TABLE_NUM; i++) {
            const aps_binding_entry_t *binding = &bindTable[i];
            if (!binding->used || binding->clusterId != cluster || binding->srcEp != ep) continue;
            if (binding->dstAddrMode == APS_SHORT_GROUPADDR_NOEP) {
                if (!pass && !aps_group_search(binding->groupAddr, ep)) {
                    sendGroup(ep, cluster, cmd, position, binding->groupAddr);
                }
                continue;
            }
            bool coordinator = findbind->addrCoordinatorSet &&
                !memcmp(binding->dstExtAddrInfo.extAddr, findbind->extAddrCoordinator, sizeof(extAddr_t));
            if (coordinator == pass) sendDirect(ep, cluster, cmd, position, binding, coordinator, probe);
        }
    }
}
