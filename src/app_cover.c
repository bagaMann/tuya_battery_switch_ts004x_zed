#include "app_main.h"

#define COVER_CLUSTER ZCL_CLUSTER_CLOSURES_WINDOW_COVERING

static status_t coverSend(uint8_t endpoint, epInfo_t *destination, uint8_t command,
                          uint8_t position, uint8_t *apsCounter) {
    uint8_t payloadSize = command == ZCL_CMD_GO_TO_LIFT_PERCENTAGE ? 1 : 0;
    uint8_t sequence = ZCL_SEQ_NUM;
    if (apsCounter) {
        return zcl_sendCmdWithApsCounter(endpoint, destination, COVER_CLUSTER, command, TRUE,
                                        ZCL_FRAME_CLIENT_SERVER_DIR, TRUE, 0, sequence,
                                        payloadSize, &position, apsCounter);
    }

    switch (command) {
        case ZCL_CMD_UP_OPEN:
            return zcl_windowCovering_upOpen(endpoint, destination, TRUE, sequence);
        case ZCL_CMD_DOWN_CLOSE:
            return zcl_windowCovering_downClose(endpoint, destination, TRUE, sequence);
        case ZCL_CMD_STOP:
            return zcl_windowCovering_stop(endpoint, destination, TRUE, sequence);
        default:
            return zcl_sendCmd(endpoint, destination, COVER_CLUSTER, command, TRUE,
                               ZCL_FRAME_CLIENT_SERVER_DIR, TRUE, 0, sequence, payloadSize, &position);
    }
}

static void coverComplete(repeat_cmd_t *pending) {
    pending->used = false;
    if (repeat_cmd_num) {
        repeat_cmd_num--;
    }
}

static void coverSendDirect(repeat_cmd_t *pending) {
    epInfo_t destination;
    TL_SETSTRUCTCONTENT(destination, 0);
    destination.profileId = HA_PROFILE_ID;
    destination.dstAddrMode = pending->dstAddrMode;
    destination.dstEp = pending->dstEp;
    destination.dstAddr = pending->dstAddr;
    destination.txOptions = APS_TX_OPT_ACK_TX;

    if (coverSend(pending->srcEp, &destination, pending->cmdId, pending->coverPosition,
                  &pending->coverApsCounter) != ZCL_STA_SUCCESS) {
        coverComplete(pending);
    }
}

void app_cover_confirm(apsdeDataConf_t *confirm) {
    if (confirm->dstAddrMode != APS_LONG_DSTADDR_WITHEP) {
        return;
    }
    repeat_cmd_t *pending = app_find_repeat_cmd(COVER_CLUSTER, confirm->srcEndpoint, confirm->dstEndpoint,
                                               confirm->dstAddrMode, (tl_zb_addr_t *)&confirm->dstAddr);
    if (!pending || pending->coverApsCounter != confirm->apsCnt) {
        return;
    }

    if (pending->coverNextEp) {
        pending->srcEp = pending->coverNextEp;
        pending->cmdId = pending->coverNextCmd;
        pending->coverPosition = pending->coverNextPosition;
        pending->coverNextEp = 0;
        pending->coverRetried = false;
        coverSendDirect(pending);
    } else if (confirm->status != APS_STATUS_SUCCESS && !pending->coverRetried) {
        pending->coverRetried = true;
        coverSendDirect(pending);
    } else {
        coverComplete(pending);
    }
}

static void coverSendGroup(uint8_t endpoint, uint16_t group, uint8_t command, uint8_t position) {
    epInfo_t destination;
    TL_SETSTRUCTCONTENT(destination, 0);
    destination.profileId = HA_PROFILE_ID;
    destination.dstAddrMode = APS_SHORT_GROUPADDR_NOEP;
    destination.dstAddr.shortAddr = group;
    coverSend(endpoint, &destination, command, position, NULL);
}

void app_cover_send(uint8_t endpoint, uint8_t command, uint8_t position) {
    uint16_t groups[APS_GROUP_TABLE_NUM];
    uint8_t groupCount = 0;
    aps_group_list_get(&groupCount, groups);
    for (uint8_t i = 0; i < groupCount; i++) {
        if (aps_group_search(groups[i], endpoint)) {
            coverSendGroup(endpoint, groups[i], command, position);
        }
    }

    const aps_binding_entry_t *binding = bindTblEntryGet();
    for (uint8_t i = 0; i < APS_BINDING_TABLE_NUM; i++, binding++) {
        if (!binding->used || binding->clusterId != COVER_CLUSTER || binding->srcEp != endpoint) {
            continue;
        }

        if (binding->dstAddrMode == APS_SHORT_GROUPADDR_NOEP) {
            if (!aps_group_search(binding->groupAddr, endpoint)) {
                coverSendGroup(endpoint, binding->groupAddr, command, position);
            }
            continue;
        }

        uint8_t dstEp = binding->dstExtAddrInfo.dstEp;
        tl_zb_addr_t address;
        memcpy(address.extAddr, binding->dstExtAddrInfo.extAddr, sizeof(address.extAddr));

        // Wait for APS to finish retransmitting before sending another command to this motor.
        // A Stop on another button of the same remote must also supersede a pending movement.
        repeat_cmd_t *pending = app_find_repeat_cmd(COVER_CLUSTER, 0, dstEp, APS_LONG_DSTADDR_WITHEP, &address);
        if (pending) {
            pending->coverNextEp = endpoint;
            pending->coverNextCmd = command;
            pending->coverNextPosition = position;
            continue;
        }

        pending = app_add_repeat_cmd(COVER_CLUSTER, endpoint, dstEp, APS_LONG_DSTADDR_WITHEP, address, command, NULL);
        if (pending) {
            pending->coverPosition = position;
            pending->coverNextEp = 0;
            pending->coverRetried = false;
            coverSendDirect(pending);
        } else {
            epInfo_t destination;
            TL_SETSTRUCTCONTENT(destination, 0);
            destination.profileId = HA_PROFILE_ID;
            destination.dstAddrMode = APS_LONG_DSTADDR_WITHEP;
            destination.dstEp = dstEp;
            destination.dstAddr = address;
            coverSend(endpoint, &destination, command, position, NULL);
        }
    }
}
