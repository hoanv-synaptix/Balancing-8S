#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#include "driver/gpio.h"
#include "driver/uart.h"
#include "esp_err.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_system.h"
#include "esp_wifi.h"
#include "esp_wifi_default.h"
#include "esp_spiffs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "mongoose.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "stm32_ota.h"
#include "ota_cloud.h"

#define TXD_PIN GPIO_NUM_4
#define RXD_PIN GPIO_NUM_5
#define UART_PORT UART_NUM_1
#define LED_DEBUG_PIN GPIO_NUM_8  // Built-in LED on ESP32-C3 DevKit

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

// STM32 OTA state is now managed by the stm32_ota component.
// We just need a simple wrapper for the Web UI.

typedef struct {
  bool configured;
  char ssid[33];
  char pass[65];
} wifi_settings_t;

static wifi_settings_t s_wifi_settings;
static volatile wifi_state_t s_wifi_state = WIFI_STATE_AP_CONFIG;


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
      .format_if_mount_failed = true
  };
  esp_err_t ret = esp_vfs_spiffs_register(&conf);
  if (ret != ESP_OK) {
    if (ret == ESP_FAIL) ESP_LOGE(TAG, "Failed to mount or format filesystem");
    else if (ret == ESP_ERR_NOT_FOUND) ESP_LOGE(TAG, "Failed to find SPIFFS partition");
    else ESP_LOGE(TAG, "Failed to initialize SPIFFS (%s)", esp_err_to_name(ret));
    return ret;
  }
  size_t total = 0, used = 0;
  ret = esp_spiffs_info(NULL, &total, &used);
  if (ret != ESP_OK) {
    ESP_LOGE(TAG, "Failed to get SPIFFS partition information (%s)", esp_err_to_name(ret));
  } else {
    ESP_LOGI(TAG, "Partition size: total: %d, used: %d", total, used);
  }
  return ESP_OK;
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
    ota_cloud_notify_sta_connected(false);
    ESP_ERROR_CHECK_WITHOUT_ABORT(esp_wifi_connect());
  } else if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_DISCONNECTED) {
    if (s_wifi_settings.configured) {
      s_wifi_state = WIFI_STATE_STA_FAILED;
      ota_cloud_notify_sta_connected(false);
      ESP_LOGW(TAG, "STA disconnected, retrying");
      ESP_ERROR_CHECK_WITHOUT_ABORT(esp_wifi_connect());
    }
  } else if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP) {
    ip_event_got_ip_t *event = (ip_event_got_ip_t *) event_data;
    s_wifi_state = WIFI_STATE_STA_CONNECTED;
    ota_cloud_notify_sta_connected(true);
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
    
  // Enable internal pull-up on RX pin to prevent floating noise acting as an antenna
  gpio_set_pull_mode(RXD_PIN, GPIO_PULLUP_ONLY);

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

static bool parse_truthy(const char *s) {
  return s && (strcmp(s, "1") == 0 || strcasecmp(s, "true") == 0 || strcasecmp(s, "on") == 0 || strcasecmp(s, "yes") == 0);
}

static void reply_status(struct mg_connection *c) {
  esp_netif_ip_info_t sta_ip = {0};
  esp_netif_ip_info_t ap_ip = {0};
  char sta_ip_str[16] = "0.0.0.0";
  char ap_ip_str[16] = "0.0.0.0";
  ota_status_t ota = {0};
  (void) ota_cloud_get_status(&ota);

  if (s_sta_netif != NULL && esp_netif_get_ip_info(s_sta_netif, &sta_ip) == ESP_OK) {
    snprintf(sta_ip_str, sizeof(sta_ip_str), IPSTR, IP2STR(&sta_ip.ip));
  }
  if (s_ap_netif != NULL && esp_netif_get_ip_info(s_ap_netif, &ap_ip) == ESP_OK) {
    snprintf(ap_ip_str, sizeof(ap_ip_str), IPSTR, IP2STR(&ap_ip.ip));
  }

  mg_http_reply(c, 200, "Content-Type: application/json\r\n",
                "{%m:%m,%m:%m,%m:%m,%m:%s,%m:%m,%m:%s,%m:%m,%m:%s,%m:%m,%m:%m,%m:%m,%m:%m,%m:%d,%m:%d,%m:%d,%m:%d,%m:%d,%m:%s,%m:%s,%m:%s,%m:%s,%m:%s}\n",
                MG_ESC("wifi_state"), MG_ESC(wifi_state_name(s_wifi_state)),
                MG_ESC("ap_ip"), MG_ESC(ap_ip_str),
                MG_ESC("sta_ip"), MG_ESC(sta_ip_str),
                MG_ESC("configured"), s_wifi_settings.configured ? "true" : "false",
                MG_ESC("ssid"), MG_ESC(s_wifi_settings.configured ? s_wifi_settings.ssid : ""),
                MG_ESC("ota_state"), MG_ESC(ota_cloud_state_name(ota.state)),
                MG_ESC("ota_busy"), ota.busy ? "true" : "false",
                MG_ESC("ota_cancel_requested"), ota.cancel_requested ? "true" : "false",
                MG_ESC("ota_sta_connected"), ota.sta_connected ? "true" : "false",
                MG_ESC("ota_pending_flash"), ota.pending_flash ? "true" : "false",
                MG_ESC("ota_auto_check"), ota.auto_check ? "true" : "false",
                MG_ESC("ota_auto_flash"), ota.auto_flash ? "true" : "false",
                MG_ESC("ota_check_interval_sec"), (int) ota.check_interval_sec,
                MG_ESC("ota_bytes_done"), (int) ota.bytes_done,
                MG_ESC("ota_bytes_total"), (int) ota.bytes_total,
                MG_ESC("ota_current_version_code"), ota.current_version_code,
                MG_ESC("ota_target_version_code"), ota.target_version_code,
                MG_ESC("ota_current_version_label"), MG_ESC(ota.current_version_label),
                MG_ESC("ota_target_version_label"), MG_ESC(ota.target_version_label),
                MG_ESC("ota_manifest_url"), MG_ESC(ota.manifest_url),
                MG_ESC("ota_firmware_url"), MG_ESC(ota.firmware_url),
                MG_ESC("ota_last_error"), MG_ESC(ota.last_error));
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
static void reply_index(struct mg_connection *c) {
  ota_config_t cfg = {0};
  (void) ota_cloud_get_config(&cfg);

  mg_http_reply(c, 200, "Content-Type: text/html; charset=utf-8\r\n",
                "<!doctype html><html><head><meta name='viewport' content='width=device-width,initial-scale=1'>"
                "<title>BMS Gateway OTA</title>"
                "<style>body{font-family:system-ui,sans-serif;max-width:920px;margin:0 auto;padding:20px;line-height:1.45}"
                "section{border:1px solid #ddd;border-radius:12px;padding:16px;margin:14px 0}"
                "input[type=text],input[type=url],input[type=number]{width:100%;padding:8px;margin:4px 0 10px}"
                "button{padding:8px 14px;margin:4px 6px 4px 0} pre{white-space:pre-wrap;background:#111;color:#0f0;padding:12px;border-radius:10px;min-height:120px}</style>"
                "</head><body>"
                "<h1>BMS Gateway</h1>"
                "<section><h2>WiFi Setup</h2>"
                "<form action='/save' method='POST'>"
                "<label>SSID</label><input name='ssid' maxlength='32' required>"
                "<label>Password</label><input type='password' name='pass' minlength='8' maxlength='63'>"
                "<button type='submit'>Save and reboot</button></form></section>"
                "<section><h2>STM32 Local Upload</h2>"
                "<input type='file' id='otafile' accept='.bin'>"
                "<button type='button' onclick='uploadLocal()'>Upload & Flash</button>"
                "</section>"
                "<section><h2>Cloud OTA</h2>"
                "<label>Manifest URL</label><input type='url' id='manifest_url' placeholder='https://github.com/.../ota-manifest.json' value='%s'>"
                "<label><input type='checkbox' id='auto_check'> Auto check</label> "
                "<label><input type='checkbox' id='auto_flash'> Auto flash</label>"
                "<label>Check interval (sec)</label><input type='number' id='check_interval_sec' min='60' step='60' value='%u'>"
                "<div>"
                "<button type='button' onclick='saveConfig()'>Save Config</button>"
                "<button type='button' onclick='checkNow()'>Check Now</button>"
                "<button type='button' onclick='startNow()'>Start Download</button>"
                "<button type='button' onclick='flashNow()'>Flash Staged</button>"
                "<button type='button' onclick='cancelNow()'>Cancel</button>"
                "</div>"
                "</section>"
                "<section><h2>Status</h2><pre id='status'>Loading...</pre></section>"
                "<script>"
                "async function post(path, data){const r=await fetch(path,{method:'POST',body:new URLSearchParams(data)});return await r.text();}"
                "function setStatusText(t){document.getElementById('status').textContent=t;}"
                "async function refresh(){const r=await fetch('/api/ota/status');const j=await r.json();"
                "document.getElementById('manifest_url').value=j.ota_manifest_url||'';"
                "document.getElementById('auto_check').checked=(j.ota_auto_check===true||j.ota_auto_check==='true');"
                "document.getElementById('auto_flash').checked=(j.ota_auto_flash===true||j.ota_auto_flash==='true');"
                "document.getElementById('check_interval_sec').value=j.ota_check_interval_sec||3600;"
                "setStatusText(JSON.stringify(j,null,2));}"
                "async function uploadLocal(){const f=document.getElementById('otafile').files[0];if(!f)return alert('Select .bin');setStatusText('Uploading local firmware...');"
                "const t=await fetch('/api/stm32/ota',{method:'POST',body:f}).then(r=>r.text());setStatusText(t);setTimeout(refresh,1000);}"
                "async function saveConfig(){const data={manifest_url:document.getElementById('manifest_url').value,auto_check:document.getElementById('auto_check').checked?'1':'0',auto_flash:document.getElementById('auto_flash').checked?'1':'0',check_interval_sec:document.getElementById('check_interval_sec').value};setStatusText(await post('/api/ota/config',data));setTimeout(refresh,500);}"
                "async function checkNow(){const data={manifest_url:document.getElementById('manifest_url').value};setStatusText(await post('/api/ota/check',data));setTimeout(refresh,500);}"
                "async function startNow(){const data={manifest_url:document.getElementById('manifest_url').value};setStatusText(await post('/api/ota/start',data));setTimeout(refresh,500);}"
                "async function flashNow(){setStatusText(await post('/api/ota/flash',{}));setTimeout(refresh,500);}"
                "async function cancelNow(){setStatusText(await post('/api/ota/cancel',{}));setTimeout(refresh,500);}"
                "refresh();setInterval(refresh,2000);"
                "</script>"
                "</body></html>",
                cfg.manifest_url, cfg.check_interval_sec);
}

static esp_err_t read_manifest_url_from_body(struct mg_http_message *hm, char *url, size_t url_len) {
  int n = mg_http_get_var(&hm->body, "manifest_url", url, url_len);
  if (n <= 0) {
    n = mg_http_get_var(&hm->body, "url", url, url_len);
  }
  return n > 0 ? ESP_OK : ESP_ERR_INVALID_ARG;
}

static void handle_ota_config(struct mg_connection *c, struct mg_http_message *hm) {
  if (mg_strcasecmp(hm->method, mg_str("POST")) != 0) {
    mg_http_reply(c, 405, "Allow: POST\r\nContent-Type: text/plain\r\n", "Method not allowed\n");
    return;
  }

  ota_config_t cfg = {0};
  (void) ota_cloud_get_config(&cfg);

  char buf[512] = {0};
  if (mg_http_get_var(&hm->body, "manifest_url", buf, sizeof(buf)) > 0) {
    snprintf(cfg.manifest_url, sizeof(cfg.manifest_url), "%s", buf);
  }
  if (mg_http_get_var(&hm->body, "auto_check", buf, sizeof(buf)) > 0) cfg.auto_check = parse_truthy(buf);
  if (mg_http_get_var(&hm->body, "auto_flash", buf, sizeof(buf)) > 0) cfg.auto_flash = parse_truthy(buf);
  if (mg_http_get_var(&hm->body, "check_interval_sec", buf, sizeof(buf)) > 0) {
    uint32_t sec = (uint32_t) strtoul(buf, NULL, 10);
    if (sec > 0) cfg.check_interval_sec = sec;
  }

  esp_err_t err = ota_cloud_set_config(&cfg);
  if (err != ESP_OK) {
    mg_http_reply(c, 400, "Content-Type: text/plain\r\n", "Invalid OTA config\n");
    return;
  }
  mg_http_reply(c, 200, "Content-Type: text/plain\r\n", "OTA config saved\n");
}

static void handle_ota_check(struct mg_connection *c, struct mg_http_message *hm) {
  if (mg_strcasecmp(hm->method, mg_str("POST")) != 0) {
    mg_http_reply(c, 405, "Allow: POST\r\nContent-Type: text/plain\r\n", "Method not allowed\n");
    return;
  }

  char url[OTA_URL_MAX_LEN] = {0};
  if (read_manifest_url_from_body(hm, url, sizeof(url)) != ESP_OK) {
    mg_http_reply(c, 400, "Content-Type: text/plain\r\n", "Missing manifest_url\n");
    return;
  }

  esp_err_t err = ota_cloud_check_now(url, false);
  if (err == ESP_ERR_INVALID_STATE) {
    mg_http_reply(c, 409, "Content-Type: text/plain\r\n", "OTA busy\n");
    return;
  }
  if (err != ESP_OK) {
    mg_http_reply(c, 400, "Content-Type: text/plain\r\n", "Failed to start OTA check\n");
    return;
  }
  mg_http_reply(c, 202, "Content-Type: text/plain\r\n", "OTA check queued\n");
}

static void handle_ota_start(struct mg_connection *c, struct mg_http_message *hm) {
  if (mg_strcasecmp(hm->method, mg_str("POST")) != 0) {
    mg_http_reply(c, 405, "Allow: POST\r\nContent-Type: text/plain\r\n", "Method not allowed\n");
    return;
  }

  char url[OTA_URL_MAX_LEN] = {0};
  if (read_manifest_url_from_body(hm, url, sizeof(url)) != ESP_OK) {
    mg_http_reply(c, 400, "Content-Type: text/plain\r\n", "Missing manifest_url\n");
    return;
  }

  esp_err_t err = ota_cloud_start_now(url, false);
  if (err == ESP_ERR_INVALID_STATE) {
    mg_http_reply(c, 409, "Content-Type: text/plain\r\n", "OTA busy\n");
    return;
  }
  if (err != ESP_OK) {
    mg_http_reply(c, 400, "Content-Type: text/plain\r\n", "Failed to start OTA\n");
    return;
  }
  mg_http_reply(c, 202, "Content-Type: text/plain\r\n", "Cloud OTA queued\n");
}

static void handle_ota_flash(struct mg_connection *c, struct mg_http_message *hm) {
  if (mg_strcasecmp(hm->method, mg_str("POST")) != 0) {
    mg_http_reply(c, 405, "Allow: POST\r\nContent-Type: text/plain\r\n", "Method not allowed\n");
    return;
  }
  (void) hm;
  esp_err_t err = ota_cloud_flash_staged_now();
  if (err == ESP_ERR_INVALID_STATE) {
    mg_http_reply(c, 409, "Content-Type: text/plain\r\n", "OTA busy\n");
    return;
  }
  if (err != ESP_OK) {
    mg_http_reply(c, 400, "Content-Type: text/plain\r\n", "Failed to flash staged firmware\n");
    return;
  }
  mg_http_reply(c, 202, "Content-Type: text/plain\r\n", "Flash queued\n");
}

static void handle_ota_cancel(struct mg_connection *c, struct mg_http_message *hm) {
  if (mg_strcasecmp(hm->method, mg_str("POST")) != 0) {
    mg_http_reply(c, 405, "Allow: POST\r\nContent-Type: text/plain\r\n", "Method not allowed\n");
    return;
  }
  (void) hm;
  ota_cloud_cancel();
  mg_http_reply(c, 202, "Content-Type: text/plain\r\n", "Cancel requested\n");
}

static void handle_stm32_ota(struct mg_connection *c, struct mg_http_message *hm) {
  if (mg_strcasecmp(hm->method, mg_str("POST")) != 0) {
    mg_http_reply(c, 405, "Content-Type: text/plain\r\n", "Method not allowed\n");
    return;
  }

  if (stm32_ota_is_in_progress()) {
    mg_http_reply(c, 409, "Content-Type: text/plain\r\n", "OTA already in progress\n");
    return;
  }

  size_t total = 0, used = 0;
  if (esp_spiffs_info(NULL, &total, &used) == ESP_OK) {
    size_t free_bytes = total > used ? total - used : 0;
    if (hm->body.len >= free_bytes && free_bytes > 0) {
      mg_http_reply(c, 413, "Content-Type: text/plain\r\n", "Firmware too large for SPIFFS\n");
      return;
    }
  }

  FILE *f = fopen("/spiffs/update.bin", "wb");
  if (!f) {
    mg_http_reply(c, 500, "Content-Type: text/plain\r\n", "Failed to open SPIFFS file\n");
    return;
  }

  size_t written = fwrite(hm->body.buf, 1, hm->body.len, f);
  fclose(f);
  if (written != hm->body.len) {
    unlink("/spiffs/update.bin");
    mg_http_reply(c, 500, "Content-Type: text/plain\r\n", "Failed to write file to SPIFFS\n");
    return;
  }

  if (ota_cloud_mark_staged("/spiffs/update.bin") != ESP_OK) {
    unlink("/spiffs/update.bin");
    mg_http_reply(c, 500, "Content-Type: text/plain\r\n", "Failed to mark pending flash\n");
    return;
  }

  if (!stm32_ota_start_update("/spiffs/update.bin")) {
    mg_http_reply(c, 500, "Content-Type: text/plain\r\n", "Failed to create OTA task\n");
    return;
  }

  mg_http_reply(c, 202, "Content-Type: text/plain\r\n", "Firmware staged. Flashing STM32...\n");
}

static void handle_stm32_ota_cloud(struct mg_connection *c, struct mg_http_message *hm) {
  handle_ota_start(c, hm);
}

static void http_handler(struct mg_connection *c, int ev, void *ev_data) {
  if (ev != MG_EV_HTTP_MSG) return;

  struct mg_http_message *hm = (struct mg_http_message *) ev_data;
  if (mg_match(hm->uri, mg_str("/"), NULL)) {
    reply_index(c);
  } else if (mg_match(hm->uri, mg_str("/save"), NULL) || mg_match(hm->uri, mg_str("/api/wifi/config"), NULL)) {
    handle_save(c, hm);
  } else if (mg_match(hm->uri, mg_str("/api/wifi/clear"), NULL)) {
    handle_clear_wifi(c, hm);
  } else if (mg_match(hm->uri, mg_str("/api/status"), NULL) || mg_match(hm->uri, mg_str("/api/ota/status"), NULL) || mg_match(hm->uri, mg_str("/status"), NULL)) {
    reply_status(c);
  } else if (mg_match(hm->uri, mg_str("/api/ota/config"), NULL)) {
    handle_ota_config(c, hm);
  } else if (mg_match(hm->uri, mg_str("/api/ota/check"), NULL)) {
    handle_ota_check(c, hm);
  } else if (mg_match(hm->uri, mg_str("/api/ota/start"), NULL)) {
    handle_ota_start(c, hm);
  } else if (mg_match(hm->uri, mg_str("/api/ota/flash"), NULL)) {
    handle_ota_flash(c, hm);
  } else if (mg_match(hm->uri, mg_str("/api/ota/cancel"), NULL)) {
    handle_ota_cancel(c, hm);
  } else if (mg_match(hm->uri, mg_str("/api/stm32/ota"), NULL)) {
    handle_stm32_ota(c, hm);
  } else if (mg_match(hm->uri, mg_str("/api/stm32/ota_cloud"), NULL)) {
    handle_stm32_ota_cloud(c, hm);
  } else {
    mg_http_reply(c, 302, "Location: http://192.168.4.1/\r\n", "");
  }
}

static void mongoose_task(void *param) {
  (void) param;
  mg_mgr_init(&mgr);
  struct mg_connection *listener = mg_http_listen(&mgr, "http://0.0.0.0:80", http_handler, NULL);
  if (!listener) {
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
  ESP_ERROR_CHECK(init_spiffs());
  ESP_ERROR_CHECK(load_wifi_settings(&s_wifi_settings));
  ESP_ERROR_CHECK(init_uart());
  ESP_ERROR_CHECK(init_wifi());

  ESP_ERROR_CHECK(ota_cloud_init());
  stm32_ota_init(UART_PORT, TXD_PIN, RXD_PIN, LED_DEBUG_PIN);

  BaseType_t task_ok = xTaskCreate(mongoose_task, "mongoose_task", 8192, NULL, 5, NULL);
  if (task_ok != pdPASS) {
    ESP_LOGE(TAG, "Failed to create mongoose_task");
  }
}











