#include "gateway_storage.h"

#include <string.h>

#include "esp_log.h"
#include "esp_spiffs.h"
#include "nvs.h"
#include "nvs_flash.h"

static const char *TAG = "gateway_storage";
static bool s_initialized;

#define WIFI_NAMESPACE "app"
#define WIFI_SSID_KEY "wifi_ssid"
#define WIFI_PASS_KEY "wifi_pass"

static esp_err_t init_nvs(void) {
  esp_err_t err = nvs_flash_init();
  if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
    ESP_LOGW(TAG, "NVS needs erase: %s", esp_err_to_name(err));
    ESP_ERROR_CHECK(nvs_flash_erase());
    err = nvs_flash_init();
  }
  return err;
}

static esp_err_t init_spiffs(void) {
  esp_vfs_spiffs_conf_t conf = {
      .base_path = "/spiffs",
      .partition_label = NULL,
      .max_files = 5,
      .format_if_mount_failed = true,
  };
  esp_err_t ret = esp_vfs_spiffs_register(&conf);
  if (ret != ESP_OK) {
    if (ret == ESP_FAIL) {
      ESP_LOGE(TAG, "Failed to mount or format filesystem");
    } else if (ret == ESP_ERR_NOT_FOUND) {
      ESP_LOGE(TAG, "Failed to find SPIFFS partition");
    } else {
      ESP_LOGE(TAG, "Failed to initialize SPIFFS (%s)", esp_err_to_name(ret));
    }
    return ret;
  }

  size_t total = 0;
  size_t used = 0;
  ret = esp_spiffs_info(NULL, &total, &used);
  if (ret != ESP_OK) {
    ESP_LOGE(TAG, "Failed to get SPIFFS partition information (%s)", esp_err_to_name(ret));
  } else {
    ESP_LOGI(TAG, "Partition size: total: %d, used: %d", total, used);
  }
  return ret;
}

esp_err_t gateway_storage_init(void) {
  if (s_initialized) {
    return ESP_OK;
  }

  esp_err_t err = init_nvs();
  if (err != ESP_OK) {
    return err;
  }

  err = init_spiffs();
  if (err == ESP_OK) {
    s_initialized = true;
  }
  return err;
}

esp_err_t gateway_storage_load_wifi_settings(gateway_wifi_settings_t *settings) {
  if (settings == NULL) {
    return ESP_ERR_INVALID_ARG;
  }

  memset(settings, 0, sizeof(*settings));

  nvs_handle_t nvs;
  esp_err_t err = nvs_open(WIFI_NAMESPACE, NVS_READONLY, &nvs);
  if (err == ESP_ERR_NVS_NOT_FOUND) {
    return ESP_OK;
  }
  if (err != ESP_OK) {
    return err;
  }

  size_t ssid_len = sizeof(settings->ssid);
  size_t pass_len = sizeof(settings->pass);
  err = nvs_get_str(nvs, WIFI_SSID_KEY, settings->ssid, &ssid_len);
  if (err == ESP_OK) {
    err = nvs_get_str(nvs, WIFI_PASS_KEY, settings->pass, &pass_len);
  }
  nvs_close(nvs);

  if (err == ESP_OK && settings->ssid[0] != '\0') {
    settings->configured = true;
  } else if (err == ESP_ERR_NVS_NOT_FOUND) {
    err = ESP_OK;
  }
  return err;
}

esp_err_t gateway_storage_save_wifi_settings(const char *ssid, const char *pass) {
  nvs_handle_t nvs;
  esp_err_t err = nvs_open(WIFI_NAMESPACE, NVS_READWRITE, &nvs);
  if (err != ESP_OK) {
    return err;
  }

  err = nvs_set_str(nvs, WIFI_SSID_KEY, ssid);
  if (err == ESP_OK) {
    err = nvs_set_str(nvs, WIFI_PASS_KEY, pass);
  }
  if (err == ESP_OK) {
    err = nvs_commit(nvs);
  }
  nvs_close(nvs);
  return err;
}

esp_err_t gateway_storage_clear_wifi_settings(void) {
  nvs_handle_t nvs;
  esp_err_t err = nvs_open(WIFI_NAMESPACE, NVS_READWRITE, &nvs);
  if (err != ESP_OK) {
    return err;
  }

  err = nvs_erase_key(nvs, WIFI_SSID_KEY);
  if (err == ESP_ERR_NVS_NOT_FOUND) {
    err = ESP_OK;
  }
  if (err == ESP_OK) {
    esp_err_t pass_err = nvs_erase_key(nvs, WIFI_PASS_KEY);
    if (pass_err != ESP_ERR_NVS_NOT_FOUND) {
      err = pass_err;
    }
  }
  if (err == ESP_OK) {
    err = nvs_commit(nvs);
  }
  nvs_close(nvs);
  return err;
}

esp_err_t gateway_storage_get_spiffs_info(size_t *total, size_t *used) {
  if (total == NULL || used == NULL) {
    return ESP_ERR_INVALID_ARG;
  }
  return esp_spiffs_info(NULL, total, used);
}
