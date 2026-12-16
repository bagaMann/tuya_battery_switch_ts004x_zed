#include "app_main.h"

void app_cmdOnOff(uint8_t ep, uint8_t command) {
    app_send_bound(ep, ZCL_CLUSTER_GEN_ON_OFF, command, 0);
}
