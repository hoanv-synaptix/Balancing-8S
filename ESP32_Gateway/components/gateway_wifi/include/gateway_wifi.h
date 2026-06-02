#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "esp_err.h"
#include "esp_netif.h"
#include "gateway_storage.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
  GATEWAY_WIFI_STATE_AP_CONFIG = 0,
  GATEWAY_WIFI_STATE_STA_CONNECTING,
  GATEWAY_WIFI_STATE_STA_CONNECTED,
  GATEWAY_WIFI_STATE_STA_FAILED,
} gateway_wifi_state_t;

esp_err_t gateway_wifi_init(const gateway_wifi_settings_t *settings);
gateway_wifi_state_t gateway_wifi_get_state(void);
const char *gateway_wifi_state_name(gateway_wifi_state_t state);
bool gateway_wifi_is_configured(void);
void gateway_wifi_get_settings(gateway_wifi_settings_t *settings);
esp_netif_t *gateway_wifi_get_sta_netif(void);
esp_netif_t *gateway_wifi_get_ap_netif(void);
bool gateway_wifi_validate_credentials(const char *ssid, const char *pass, char *err, size_t err_len);

#ifdef __cplusplus
}
#endif
