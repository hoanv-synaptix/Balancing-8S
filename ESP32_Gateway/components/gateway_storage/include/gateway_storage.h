#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define GATEWAY_WIFI_SSID_MAX_LEN 33
#define GATEWAY_WIFI_PASS_MAX_LEN 65

typedef struct gateway_wifi_settings {
  bool configured;
  char ssid[GATEWAY_WIFI_SSID_MAX_LEN];
  char pass[GATEWAY_WIFI_PASS_MAX_LEN];
} gateway_wifi_settings_t;

esp_err_t gateway_storage_init(void);
esp_err_t gateway_storage_load_wifi_settings(gateway_wifi_settings_t *settings);
esp_err_t gateway_storage_save_wifi_settings(const char *ssid, const char *pass);
esp_err_t gateway_storage_clear_wifi_settings(void);
esp_err_t gateway_storage_get_spiffs_info(size_t *total, size_t *used);

#ifdef __cplusplus
}
#endif
