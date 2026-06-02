#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define OTA_URL_MAX_LEN 512
#define OTA_VERSION_LABEL_MAX_LEN 64
#define OTA_ERROR_MAX_LEN 160

typedef enum {
    OTA_STATE_IDLE = 0,
    OTA_STATE_CHECKING,
    OTA_STATE_DOWNLOADING_MANIFEST,
    OTA_STATE_DOWNLOADING_BIN,
    OTA_STATE_VERIFYING,
    OTA_STATE_STAGING,
    OTA_STATE_FLASHING,
    OTA_STATE_SUCCESS,
    OTA_STATE_FAILED,
    OTA_STATE_CANCELED,
    OTA_STATE_WAITING_BOOTLOADER,
} ota_state_t;

typedef struct {
    bool auto_check;
    bool auto_flash;
    uint32_t check_interval_sec;
    char manifest_url[OTA_URL_MAX_LEN];
} ota_config_t;

typedef struct {
    ota_state_t state;
    bool busy;
    bool cancel_requested;
    bool sta_connected;
    bool pending_flash;
    bool auto_check;
    bool auto_flash;
    uint32_t check_interval_sec;
    uint32_t bytes_done;
    uint32_t bytes_total;
    int32_t current_version_code;
    int32_t target_version_code;
    char current_version_label[OTA_VERSION_LABEL_MAX_LEN];
    char target_version_label[OTA_VERSION_LABEL_MAX_LEN];
    char manifest_url[OTA_URL_MAX_LEN];
    char firmware_url[OTA_URL_MAX_LEN];
    char last_error[OTA_ERROR_MAX_LEN];
} ota_status_t;

esp_err_t ota_cloud_init(void);
void ota_cloud_notify_sta_connected(bool connected);
const char *ota_cloud_state_name(ota_state_t state);

esp_err_t ota_cloud_get_status(ota_status_t *out);
esp_err_t ota_cloud_get_config(ota_config_t *out);
esp_err_t ota_cloud_set_config(const ota_config_t *cfg);

esp_err_t ota_cloud_check_now(const char *manifest_url, bool force);
esp_err_t ota_cloud_start_now(const char *manifest_url, bool force);
esp_err_t ota_cloud_flash_staged_now(void);
esp_err_t ota_cloud_cancel(void);
esp_err_t ota_cloud_mark_staged(const char *filepath);

bool ota_cloud_recovery_allowed(const char *filepath);
void ota_cloud_on_stm32_result(bool success, const char *filepath, void *ctx);

#ifdef __cplusplus
}
#endif
