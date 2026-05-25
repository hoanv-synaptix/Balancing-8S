#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "driver/gpio.h"
#include "driver/uart.h"
#include "esp_err.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_system.h"
#include "esp_wifi.h"
#include "esp_wifi_default.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "mongoose.h"
#include "nvs.h"
#include "nvs_flash.h"

#define TXD_PIN GPIO_NUM_17
#define RXD_PIN GPIO_NUM_16
#define UART_PORT UART_NUM_2

#define AP_SSID "BMS_Setup_Wifi"
#define AP_PASSWORD "bmssetup123"
#define AP_CHANNEL 1
#define AP_MAX_CONNECTIONS 1

#define WIFI_NAMESPACE "app"
#define WIFI_SSID_KEY "wifi_ssid"
#define WIFI_PASS_KEY "wifi_pass"

static const char *TAG = "gateway";
static struct mg_mgr mgr;
static esp_netif_t *s_sta_netif;
static esp_netif_t *s_ap_netif;
static volatile bool s_restart_pending;
static uint64_t s_restart_at_ms;

#define RETURN_ON_ERROR(expr, message)                 \
  do {                                                 \
    esp_err_t err__ = (expr);                          \
    if (err__ != ESP_OK) {                             \
      ESP_LOGE(TAG, "%s: %s", message, esp_err_to_name(err__)); \
      return err__;                                    \
    }                                                  \
  } while (0)

typedef enum {
  WIFI_STATE_AP_CONFIG = 0,
  WIFI_STATE_STA_CONNECTING,
  WIFI_STATE_STA_CONNECTED,
  WIFI_STATE_STA_FAILED,
} wifi_state_t;

typedef enum {
  STM32_OTA_DISABLED = 0,
  STM32_OTA_IDLE,
} stm32_ota_state_t;

typedef struct {
  bool configured;
  char ssid[33];
  char pass[65];
} wifi_settings_t;

static wifi_settings_t s_wifi_settings;
static volatile wifi_state_t s_wifi_state = WIFI_STATE_AP_CONFIG;
static volatile stm32_ota_state_t s_stm32_ota_state = STM32_OTA_DISABLED;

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

static const char *stm32_ota_state_name(stm32_ota_state_t state) {
  switch (state) {
    case STM32_OTA_DISABLED:
      return "DISABLED";
    case STM32_OTA_IDLE:
      return "IDLE";
    default:
      return "UNKNOWN";
  }
}

static esp_err_t init_nvs(void) {
  esp_err_t err = nvs_flash_init();
  if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
    ESP_LOGW(TAG, "NVS needs erase: %s", esp_err_to_name(err));
    ESP_ERROR_CHECK(nvs_flash_erase());
    err = nvs_flash_init();
  }
  return err;
}

static esp_err_t load_wifi_settings(wifi_settings_t *settings) {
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

static esp_err_t save_wifi_settings(const char *ssid, const char *pass) {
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

static esp_err_t clear_wifi_settings(void) {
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

static bool valid_wifi_credentials(const char *ssid, const char *pass, char *err, size_t err_len) {
  size_t ssid_len = strlen(ssid);
  size_t pass_len = strlen(pass);

  if (ssid_len == 0 || ssid_len > 32) {
    snprintf(err, err_len, "SSID length must be 1-32 bytes");
    return false;
  }
  if (pass_len != 0 && (pass_len < 8 || pass_len > 63)) {
    snprintf(err, err_len, "Password must be empty or 8-63 bytes");
    return false;
  }
  return true;
}

static void wifi_event_handler(void *arg, esp_event_base_t event_base, int32_t event_id, void *event_data) {
  (void) arg;
  (void) event_data;

  if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_START && s_wifi_settings.configured) {
    s_wifi_state = WIFI_STATE_STA_CONNECTING;
    ESP_ERROR_CHECK_WITHOUT_ABORT(esp_wifi_connect());
  } else if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_DISCONNECTED) {
    if (s_wifi_settings.configured) {
      s_wifi_state = WIFI_STATE_STA_FAILED;
      ESP_LOGW(TAG, "STA disconnected, retrying");
      ESP_ERROR_CHECK_WITHOUT_ABORT(esp_wifi_connect());
    }
  } else if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP) {
    ip_event_got_ip_t *event = (ip_event_got_ip_t *) event_data;
    s_wifi_state = WIFI_STATE_STA_CONNECTED;
    ESP_LOGI(TAG, "STA got IP: " IPSTR, IP2STR(&event->ip_info.ip));
  }
}

static esp_err_t init_uart(void) {
  const uart_config_t uart_config = {
      .baud_rate = 115200,
      .data_bits = UART_DATA_8_BITS,
      .parity = UART_PARITY_DISABLE,
      .stop_bits = UART_STOP_BITS_1,
      .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
      .source_clk = UART_SCLK_DEFAULT,
  };

  RETURN_ON_ERROR(uart_param_config(UART_PORT, &uart_config), "uart_param_config failed");
  RETURN_ON_ERROR(uart_set_pin(UART_PORT, TXD_PIN, RXD_PIN, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE),
                  "uart_set_pin failed");
  RETURN_ON_ERROR(uart_driver_install(UART_PORT, 4096, 1024, 0, NULL, 0), "uart_driver_install failed");
  return ESP_OK;
}

static esp_err_t init_wifi(void) {
  RETURN_ON_ERROR(esp_netif_init(), "esp_netif_init failed");
  RETURN_ON_ERROR(esp_event_loop_create_default(), "esp_event_loop_create_default failed");

  s_ap_netif = esp_netif_create_default_wifi_ap();
  s_sta_netif = esp_netif_create_default_wifi_sta();
  if (s_ap_netif == NULL || s_sta_netif == NULL) {
    return ESP_FAIL;
  }

  wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
  RETURN_ON_ERROR(esp_wifi_init(&cfg), "esp_wifi_init failed");
  RETURN_ON_ERROR(esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_event_handler, NULL, NULL),
                  "register WIFI_EVENT failed");
  RETURN_ON_ERROR(esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP, wifi_event_handler, NULL, NULL),
                  "register IP_EVENT failed");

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

  RETURN_ON_ERROR(esp_wifi_set_mode(s_wifi_settings.configured ? WIFI_MODE_APSTA : WIFI_MODE_AP),
                  "esp_wifi_set_mode failed");
  RETURN_ON_ERROR(esp_wifi_set_config(WIFI_IF_AP, &ap_config), "esp_wifi_set_config AP failed");
  if (s_wifi_settings.configured) {
    RETURN_ON_ERROR(esp_wifi_set_config(WIFI_IF_STA, &sta_config), "esp_wifi_set_config STA failed");
  }
  RETURN_ON_ERROR(esp_wifi_start(), "esp_wifi_start failed");

  ESP_LOGI(TAG, "AP started: ssid=%s password=%s", AP_SSID, AP_PASSWORD);
  return ESP_OK;
}

static void reply_status(struct mg_connection *c) {
  esp_netif_ip_info_t sta_ip = {0};
  esp_netif_ip_info_t ap_ip = {0};
  char sta_ip_str[16] = "0.0.0.0";
  char ap_ip_str[16] = "0.0.0.0";

  if (s_sta_netif != NULL && esp_netif_get_ip_info(s_sta_netif, &sta_ip) == ESP_OK) {
    snprintf(sta_ip_str, sizeof(sta_ip_str), IPSTR, IP2STR(&sta_ip.ip));
  }
  if (s_ap_netif != NULL && esp_netif_get_ip_info(s_ap_netif, &ap_ip) == ESP_OK) {
    snprintf(ap_ip_str, sizeof(ap_ip_str), IPSTR, IP2STR(&ap_ip.ip));
  }

  mg_http_reply(c, 200, "Content-Type: application/json\r\n",
                "{%m:%m,%m:%m,%m:%m,%m:%s,%m:%m,%m:%m}\n",
                MG_ESC("wifi_state"), MG_ESC(wifi_state_name(s_wifi_state)),
                MG_ESC("ap_ip"), MG_ESC(ap_ip_str),
                MG_ESC("sta_ip"), MG_ESC(sta_ip_str),
                MG_ESC("configured"), s_wifi_settings.configured ? "true" : "false",
                MG_ESC("ssid"), MG_ESC(s_wifi_settings.configured ? s_wifi_settings.ssid : ""),
                MG_ESC("stm32_ota"), MG_ESC(stm32_ota_state_name(s_stm32_ota_state)));
}

static void reply_index(struct mg_connection *c) {
  mg_http_reply(c, 200, "Content-Type: text/html; charset=utf-8\r\n",
                "<!doctype html><html><head><meta name='viewport' content='width=device-width,initial-scale=1'>"
                "<title>BMS Setup</title></head><body>"
                "<h2>BMS Setup WiFi</h2>"
                "<form action='/save' method='POST'>"
                "<label>SSID <input name='ssid' maxlength='32' required></label><br>"
                "<label>Password <input type='password' name='pass' minlength='8' maxlength='63'></label><br>"
                "<button type='submit'>Save and reboot</button>"
                "</form>"
                "<p><a href='/api/status'>Status JSON</a></p>"
                "</body></html>");
}

static void handle_save(struct mg_connection *c, struct mg_http_message *hm) {
  if (mg_strcasecmp(hm->method, mg_str("POST")) != 0) {
    mg_http_reply(c, 405, "Allow: POST\r\nContent-Type: text/plain\r\n", "Method not allowed\n");
    return;
  }

  char ssid[33] = {0};
  char pass[65] = {0};
  int ssid_len = mg_http_get_var(&hm->body, "ssid", ssid, sizeof(ssid));
  int pass_len = mg_http_get_var(&hm->body, "pass", pass, sizeof(pass));
  char validation_error[80] = {0};

  if (ssid_len <= 0 || pass_len < 0) {
    mg_http_reply(c, 400, "Content-Type: text/plain\r\n", "Missing ssid or pass\n");
    return;
  }
  if (!valid_wifi_credentials(ssid, pass, validation_error, sizeof(validation_error))) {
    mg_http_reply(c, 400, "Content-Type: text/plain\r\n", "%s\n", validation_error);
    return;
  }

  esp_err_t err = save_wifi_settings(ssid, pass);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "save_wifi_settings failed: %s", esp_err_to_name(err));
    mg_http_reply(c, 500, "Content-Type: text/plain\r\n", "Failed to save WiFi settings\n");
    return;
  }

  mg_http_reply(c, 200, "Content-Type: text/plain\r\n", "Saved. Rebooting to connect to %s...\n", ssid);
  s_restart_pending = true;
  s_restart_at_ms = mg_millis() + 1000;
}

static void handle_clear_wifi(struct mg_connection *c, struct mg_http_message *hm) {
  if (mg_strcasecmp(hm->method, mg_str("POST")) != 0 && mg_strcasecmp(hm->method, mg_str("DELETE")) != 0) {
    mg_http_reply(c, 405, "Allow: POST, DELETE\r\nContent-Type: text/plain\r\n", "Method not allowed\n");
    return;
  }

  esp_err_t err = clear_wifi_settings();
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "clear_wifi_settings failed: %s", esp_err_to_name(err));
    mg_http_reply(c, 500, "Content-Type: text/plain\r\n", "Failed to clear WiFi settings\n");
    return;
  }

  mg_http_reply(c, 200, "Content-Type: text/plain\r\n", "WiFi settings cleared. Rebooting...\n");
  s_restart_pending = true;
  s_restart_at_ms = mg_millis() + 1000;
}

static void handle_stm32_ota(struct mg_connection *c, struct mg_http_message *hm) {
  (void) hm;
  mg_http_reply(c, 501, "Content-Type: application/json\r\n",
                "{%m:%m,%m:%m}\n",
                MG_ESC("state"), MG_ESC(stm32_ota_state_name(s_stm32_ota_state)),
                MG_ESC("error"), MG_ESC("STM32 OTA upload/YMODEM pipeline is not enabled yet"));
}

static void http_handler(struct mg_connection *c, int ev, void *ev_data) {
  if (ev != MG_EV_HTTP_MSG) {
    return;
  }

  struct mg_http_message *hm = (struct mg_http_message *) ev_data;
  if (mg_match(hm->uri, mg_str("/"), NULL)) {
    reply_index(c);
  } else if (mg_match(hm->uri, mg_str("/save"), NULL) || mg_match(hm->uri, mg_str("/api/wifi/config"), NULL)) {
    handle_save(c, hm);
  } else if (mg_match(hm->uri, mg_str("/api/wifi/clear"), NULL)) {
    handle_clear_wifi(c, hm);
  } else if (mg_match(hm->uri, mg_str("/api/status"), NULL) || mg_match(hm->uri, mg_str("/status"), NULL)) {
    reply_status(c);
  } else if (mg_match(hm->uri, mg_str("/api/stm32/ota"), NULL)) {
    handle_stm32_ota(c, hm);
  } else {
    mg_http_reply(c, 302, "Location: http://192.168.4.1/\r\n", "");
  }
}

static void mongoose_task(void *param) {
  (void) param;

  mg_mgr_init(&mgr);
  struct mg_connection *listener = mg_http_listen(&mgr, "http://0.0.0.0:80", http_handler, NULL);
  if (listener == NULL) {
    ESP_LOGE(TAG, "Failed to start HTTP listener");
    mg_mgr_free(&mgr);
    vTaskDelete(NULL);
    return;
  }

  ESP_LOGI(TAG, "HTTP server listening on port 80");
  for (;;) {
    mg_mgr_poll(&mgr, 100);
    if (s_restart_pending && mg_millis() >= s_restart_at_ms) {
      ESP_LOGI(TAG, "Restarting");
      esp_restart();
    }
  }
}

void app_main(void) {
  ESP_ERROR_CHECK(init_nvs());
  ESP_ERROR_CHECK(load_wifi_settings(&s_wifi_settings));
  ESP_ERROR_CHECK(init_uart());
  ESP_ERROR_CHECK(init_wifi());

  BaseType_t task_ok = xTaskCreate(mongoose_task, "mongoose_task", 8192, NULL, 5, NULL);
  if (task_ok != pdPASS) {
    ESP_LOGE(TAG, "Failed to create mongoose_task");
  }
}
