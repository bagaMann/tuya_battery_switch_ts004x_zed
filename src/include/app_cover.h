#ifndef SRC_INCLUDE_APP_COVER_H_
#define SRC_INCLUDE_APP_COVER_H_

void app_cover_send(uint8_t endpoint, uint8_t command, uint8_t position);
void app_cover_confirm(apsdeDataConf_t *confirm);

#endif
