#include "app_main.h"

// Direct On/Off and Window Covering commands share the same delivery rules.
// A retry after local queue rejection is different from a missing ACK.
static ev_timer_event_t *submitTimer;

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

static void submit(repeat_cmd_t *entry) {
    epInfo_t dst;
    TL_SETSTRUCTCONTENT(dst, 0);
    dst.profileId = HA_PROFILE_ID;
    dst.dstAddrMode = entry->dstAddrMode;
    dst.dstEp = entry->dstEp;
    dst.dstAddr = entry->dstAddr;
    dst.txOptions = APS_TX_OPT_ACK_TX;
    entry->submitPending = false;
    status_t status = sendFrame(entry->srcEp, &dst, entry->clId, entry->cmdId,
                                entry->coverPosition, &entry->apsCounter);
    APP_DEBUG(DEBUG_REPEAT_EN, "direct: ep %d cluster %x cmd %d status %x aps %d\r\n",
              entry->srcEp, entry->clId, entry->cmdId, status, entry->apsCounter);
    if (status == ZCL_STA_SUCCESS) return;

    if (!entry->retried) {
        if (!submitTimer) submitTimer = TL_ZB_TIMER_SCHEDULE(resubmitCb, NULL, TIMEOUT_50MS);
        if (submitTimer) {
            entry->submitPending = true;
            return;
        }
    }
    complete(entry);
}

static int32_t resubmitCb(void *args) {
    submitTimer = NULL;
    for (uint8_t i = 0; i < REPEAT_CMD_NUM; i++) {
        repeat_cmd_t *entry = app_repeat_entry(i);
        if (entry->used && entry->submitPending) {
            if (!zb_isDeviceJoinedNwk()) {
                complete(entry);
                continue;
            }
            entry->retried = true;
            submit(entry);
        }
    }
    if (!repeat_cmd_num) clearButtonSleepTimer();
    return -1;
}

void app_bound_confirm(apsdeDataConf_t *confirm) {
    if (confirm->dstAddrMode != APS_LONG_DSTADDR_WITHEP) return;
    repeat_cmd_t *entry = app_find_repeat_cmd(confirm->clusterId, confirm->srcEndpoint,
        confirm->dstEndpoint, confirm->dstAddrMode, (tl_zb_addr_t *)&confirm->dstAddr);
    if (!entry || entry->submitPending || entry->apsCounter != confirm->apsCnt) return;

    // APS already retries the original frame. A new Toggle could undo it.
    bool toggle = entry->clId == ZCL_CLUSTER_GEN_ON_OFF && entry->cmdId == ZCL_CMD_ONOFF_TOGGLE;
    if (confirm->status != APS_STATUS_SUCCESS && !toggle && !entry->retried && zb_isDeviceJoinedNwk()) {
        entry->retried = true;
        submit(entry);
    } else {
        complete(entry);
    }
}

static void sendDirect(uint8_t ep, uint16_t cluster, uint8_t command, uint8_t position,
                       const aps_binding_entry_t *binding) {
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
            if (coordinator == pass) sendDirect(ep, cluster, cmd, position, binding);
        }
    }
}
