#include "gateway_wifi.h"

#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "gateway_storage.h"
#include "ota_cloud.h"
#include "sys_config.h"

#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "esp_wifi_default.h"

static const char *TAG = "gateway_wifi";

#define AP_SSID CONFIG_WIFI_AP_SSID
#define AP_PASSWORD CONFIG_WIFI_AP_PASSWORD
#define AP_CHANNEL CONFIG_WIFI_AP_CHANNEL
#define AP_MAX_CONNECTIONS CONFIG_WIFI_MAX_CONN

typedef enum {
  WIFI_STATE_AP_CONFIG = GATEWAY_WIFI_STATE_AP_CONFIG,
  WIFI_STATE_STA_CONNECTING = GATEWAY_WIFI_STATE_STA_CONNECTING,
  WIFI_STATE_STA_CONNECTED = GATEWAY_WIFI_STATE_STA_CONNECTED,
  WIFI_STATE_STA_FAILED = GATEWAY_WIFI_STATE_STA_FAILED,
} wifi_state_t;

static gateway_wifi_settings_t s_wifi_settings;
static volatile wifi_state_t s_wifi_state = WIFI_STATE_AP_CONFIG;
static esp_netif_t *s_sta_netif;
static esp_netif_t *s_ap_netif;
static bool s_initialized;

static const char *wifi_state_name(wifi_state_t state) {
  switch (state) {
    case WIFI_STATE_AP_CONFIG:
      return "AP_CONFIG";
    case WIFI_STATE_STA_CONNECTING:
      return "STA_CONNECTING";
    case WIFI_STATE_STA_CONNECTED:
      return "STA_CONNECTED";
    case WIFI_STATE_STA_FAILED:
      return "STA_FAILED";
    default:
      return "UNKNOWN";
  }
}

static void wifi_event_handler(void *arg, esp_event_base_t event_base, int32_t event_id, void *event_data) {
  (void) arg;
  (void) event_data;

  if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_START && s_wifi_settings.configured) {
    s_wifi_state = WIFI_STATE_STA_CONNECTING;
    ota_cloud_notify_sta_connected(false);
    ESP_ERROR_CHECK_WITHOUT_ABORT(esp_wifi_connect());
  } else if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_DISCONNECTED) {
    if (s_wifi_settings.configured) {
      s_wifi_state = WIFI_STATE_STA_FAILED;
      ota_cloud_notify_sta_connected(false);
      ESP_LOGW(TAG, "STA disconnected, retrying & turning on AP fallback");
      esp_wifi_set_mode(WIFI_MODE_APSTA);
      ESP_ERROR_CHECK_WITHOUT_ABORT(esp_wifi_connect());
    }
  } else if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP) {
    ip_event_got_ip_t *event = (ip_event_got_ip_t *) event_data;
    s_wifi_state = WIFI_STATE_STA_CONNECTED;
    ota_cloud_notify_sta_connected(true);
    esp_wifi_set_mode(WIFI_MODE_STA);
    ESP_LOGI(TAG, "STA got IP: " IPSTR ". AP disabled to save power.", IP2STR(&event->ip_info.ip));
  }
}

const char *gateway_wifi_state_name(gateway_wifi_state_t state) {
  return wifi_state_name((wifi_state_t) state);
}

bool gateway_wifi_validate_credentials(const char *ssid, const char *pass, char *err, size_t err_len) {
  size_t ssid_len = ssid ? strlen(ssid) : 0;
  size_t pass_len = pass ? strlen(pass) : 0;

  if (ssid_len == 0 || ssid_len > (GATEWAY_WIFI_SSID_MAX_LEN - 1)) {
    if (err != NULL && err_len > 0) {
      snprintf(err, err_len, "SSID length must be 1-32 bytes");
    }
    return false;
  }
  if (pass_len != 0 && (pass_len < 8 || pass_len > (GATEWAY_WIFI_PASS_MAX_LEN - 2))) {
    if (err != NULL && err_len > 0) {
      snprintf(err, err_len, "Password must be empty or 8-63 bytes");
    }
    return false;
  }
  return true;
}

void gateway_wifi_get_settings(gateway_wifi_settings_t *settings) {
  if (settings == NULL) {
    return;
  }
  *settings = s_wifi_settings;
}

gateway_wifi_state_t gateway_wifi_get_state(void) {
  return (gateway_wifi_state_t) s_wifi_state;
}

bool gateway_wifi_is_configured(void) {
  return s_wifi_settings.configured;
}

esp_netif_t *gateway_wifi_get_sta_netif(void) {
  return s_sta_netif;
}

esp_netif_t *gateway_wifi_get_ap_netif(void) {
  return s_ap_netif;
}

esp_err_t gateway_wifi_init(const gateway_wifi_settings_t *settings) {
  if (s_initialized) {
    return ESP_OK;
  }

  memset(&s_wifi_settings, 0, sizeof(s_wifi_settings));
  if (settings != NULL) {
    s_wifi_settings = *settings;
  }

  ESP_ERROR_CHECK(esp_netif_init());
  ESP_ERROR_CHECK(esp_event_loop_create_default());

  s_ap_netif = esp_netif_create_default_wifi_ap();
  s_sta_netif = esp_netif_create_default_wifi_sta();
  if (s_ap_netif == NULL || s_sta_netif == NULL) {
    return ESP_FAIL;
  }

  wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
  ESP_ERROR_CHECK(esp_wifi_init(&cfg));
  ESP_ERROR_CHECK(esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_event_handler, NULL, NULL));
  ESP_ERROR_CHECK(esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP, wifi_event_handler, NULL, NULL));

  wifi_config_t ap_config = {
      .ap = {
          .ssid = AP_SSID,
          .ssid_len = strlen(AP_SSID),
          .channel = AP_CHANNEL,
          .password = AP_PASSWORD,
          .max_connection = AP_MAX_CONNECTIONS,
          .authmode = WIFI_AUTH_WPA2_PSK,
      },
  };

  wifi_config_t sta_config = {0};
  if (s_wifi_settings.configured) {
    strncpy((char *) sta_config.sta.ssid, s_wifi_settings.ssid, sizeof(sta_config.sta.ssid));
    strncpy((char *) sta_config.sta.password, s_wifi_settings.pass, sizeof(sta_config.sta.password));
    sta_config.sta.threshold.authmode = WIFI_AUTH_OPEN;
    s_wifi_state = WIFI_STATE_STA_CONNECTING;
  } else {
    s_wifi_state = WIFI_STATE_AP_CONFIG;
  }

  ESP_ERROR_CHECK(esp_wifi_set_mode(s_wifi_settings.configured ? WIFI_MODE_APSTA : WIFI_MODE_AP));
  ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &ap_config));
  if (s_wifi_settings.configured) {
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &sta_config));
  }
  ESP_ERROR_CHECK(esp_wifi_start());
  ESP_ERROR_CHECK(esp_wifi_set_ps(WIFI_PS_NONE));

  ESP_LOGI(TAG, "AP started: ssid=%s password=%s", AP_SSID, AP_PASSWORD);
  s_initialized = true;
  return ESP_OK;
}

