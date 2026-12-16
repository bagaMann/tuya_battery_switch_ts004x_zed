#include "app_main.h"

void app_cover_send(uint8_t endpoint, uint8_t command, uint8_t position) {
    app_send_bound(endpoint, ZCL_CLUSTER_CLOSURES_WINDOW_COVERING, command, position);
}
