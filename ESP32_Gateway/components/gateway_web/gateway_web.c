#include "gateway_web.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include "gateway_storage.h"
#include "gateway_wifi.h"
#include "mongoose.h"
#include "ota_cloud.h"
#include "stm32_ota.h"

#include "esp_log.h"
#include "esp_netif.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "gateway_web";
static struct mg_mgr mgr;
static bool s_initialized;
static volatile bool s_restart_pending;
static uint64_t s_restart_at_ms;

typedef struct {
  unsigned long long total;
  char last_method[8];
  char last_uri[80];
  char last_action[32];
  char last_detail[96];
  unsigned long last_body_len;
  int last_status;
} http_trace_t;

static http_trace_t s_http;
static char s_index_html[12288];

static void copy_mg_str(char *dst, size_t dst_len, struct mg_str s) {
  if (dst == NULL || dst_len == 0) {
    return;
  }
  size_t n = s.len < dst_len - 1 ? s.len : dst_len - 1;
  if (n > 0 && s.buf != NULL) {
    memcpy(dst, s.buf, n);
  }
  dst[n] = '\0';
}

static void safe_copy(char *dst, size_t len, const char *src) {
  if (dst == NULL || len == 0) {
    return;
  }
  snprintf(dst, len, "%s", src ? src : "");
}

static void http_touch(struct mg_http_message *hm) {
  s_http.total++;
  s_http.last_body_len = hm ? (unsigned long) hm->body.len : 0;
  if (hm != NULL) {
    copy_mg_str(s_http.last_method, sizeof(s_http.last_method), hm->method);
    copy_mg_str(s_http.last_uri, sizeof(s_http.last_uri), hm->uri);
  }
}

static void http_note(const char *action, const char *detail, int status) {
  safe_copy(s_http.last_action, sizeof(s_http.last_action), action);
  safe_copy(s_http.last_detail, sizeof(s_http.last_detail), detail);
  s_http.last_status = status;
}

static void http_reply_text(struct mg_connection *c, int status, const char *headers,
                            const char *action, const char *detail, const char *fmt, ...) {
  char body[768];
  va_list ap;
  va_start(ap, fmt);
  mg_vsnprintf(body, sizeof(body), fmt, &ap);
  va_end(ap);
  mg_http_reply(c, status, headers, "%s", body);
  http_note(action, detail, status);
}

static void schedule_restart(void) {
  s_restart_pending = true;
  s_restart_at_ms = mg_millis() + 1000;
}

static bool parse_truthy(const char *s) {
  return s && (strcmp(s, "1") == 0 || strcasecmp(s, "true") == 0 || strcasecmp(s, "on") == 0 || strcasecmp(s, "yes") == 0);
}
static bool read_query_u32(struct mg_str query, const char *name, uint32_t *out) {
  char buf[32] = {0};
  if (mg_http_get_var(&query, name, buf, sizeof(buf)) <= 0) {
    return false;
  }
  char *end = NULL;
  unsigned long value = strtoul(buf, &end, 10);
  if (end == buf) {
    return false;
  }
  if (out != NULL) {
    *out = (uint32_t) value;
  }
  return true;
}


static void reply_status(struct mg_connection *c) {
  esp_netif_ip_info_t sta_ip = {0};
  esp_netif_ip_info_t ap_ip = {0};
  char sta_ip_str[16] = "0.0.0.0";
  char ap_ip_str[16] = "0.0.0.0";
  gateway_wifi_settings_t wifi = {0};
  ota_status_t ota = {0};

  gateway_wifi_get_settings(&wifi);
  (void) ota_cloud_get_status(&ota);
  bool stm32_busy = stm32_ota_is_in_progress();
  bool stm32_ready = ota.pending_flash && !stm32_busy;

  esp_netif_t *sta_netif = gateway_wifi_get_sta_netif();
  esp_netif_t *ap_netif = gateway_wifi_get_ap_netif();
  if (sta_netif != NULL && esp_netif_get_ip_info(sta_netif, &sta_ip) == ESP_OK) {
    snprintf(sta_ip_str, sizeof(sta_ip_str), IPSTR, IP2STR(&sta_ip.ip));
  }
  if (ap_netif != NULL && esp_netif_get_ip_info(ap_netif, &ap_ip) == ESP_OK) {
    snprintf(ap_ip_str, sizeof(ap_ip_str), IPSTR, IP2STR(&ap_ip.ip));
  }

  mg_http_reply(c, 200, "Content-Type: application/json\r\n",
                "{%m:%m,%m:%m,%m:%m,%m:%s,%m:%m,%m:%m,%m:%s,%m:%s,%m:%s,%m:%s,%m:%s,%m:%s,%m:%s,%m:%s,%m:%d,%m:%d,%m:%d,%m:%d,%m:%d,%m:%m,%m:%m,%m:%m,%m:%m,%m:%m,%m:%llu,%m:%m,%m:%m,%m:%m,%m:%m,%m:%d,%m:%d}\n",
                MG_ESC("wifi_state"), MG_ESC(gateway_wifi_state_name(gateway_wifi_get_state())),
                MG_ESC("ap_ip"), MG_ESC(ap_ip_str),
                MG_ESC("sta_ip"), MG_ESC(sta_ip_str),
                MG_ESC("configured"), gateway_wifi_is_configured() ? "true" : "false",
                MG_ESC("ssid"), MG_ESC(gateway_wifi_is_configured() ? wifi.ssid : ""),
                MG_ESC("ota_state"), MG_ESC(ota_cloud_state_name(ota.state)),
                MG_ESC("ota_busy"), ota.busy ? "true" : "false",
                MG_ESC("ota_cancel_requested"), ota.cancel_requested ? "true" : "false",
                MG_ESC("ota_sta_connected"), ota.sta_connected ? "true" : "false",
                MG_ESC("ota_pending_flash"), ota.pending_flash ? "true" : "false",
                MG_ESC("stm32_ota_busy"), stm32_busy ? "true" : "false",
                MG_ESC("stm32_ota_ready"), stm32_ready ? "true" : "false",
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
                MG_ESC("ota_last_error"), MG_ESC(ota.last_error),
                MG_ESC("http_rx_total"), s_http.total,
                MG_ESC("http_last_method"), MG_ESC(s_http.last_method),
                MG_ESC("http_last_uri"), MG_ESC(s_http.last_uri),
                MG_ESC("http_last_action"), MG_ESC(s_http.last_action),
                MG_ESC("http_last_detail"), MG_ESC(s_http.last_detail),
                MG_ESC("http_last_body_len"), (int) s_http.last_body_len,
                MG_ESC("http_last_status"), s_http.last_status);
}

#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wformat-truncation"
#endif
static void build_index_html(ota_config_t cfg) {
  int n = snprintf(s_index_html, sizeof(s_index_html),
    "<!doctype html><html lang='vi'><head><meta name='viewport' content='width=device-width,initial-scale=1,viewport-fit=cover'>"
    "<meta charset='utf-8'><title>BMS Gateway Setup</title>"
    "<style>"
    ":root{--bg:#07111b;--bg2:#0c1626;--card:#0f1a2c;--card2:#13213a;--text:#eef5ff;--muted:#8fa6c8;--line:rgba(255,255,255,.10);--accent:#72e7ff;--shadow:0 20px 60px rgba(0,0,0,.35);}"
    "*{box-sizing:border-box}html{scroll-behavior:smooth}body{margin:0;color:var(--text);font-family:Inter,system-ui,-apple-system,sans-serif;background:linear-gradient(180deg,var(--bg),var(--bg2));min-height:100vh;}"
    ".shell{max-width:480px;margin:0 auto;padding:24px 16px;}"
    ".hero{border:1px solid var(--line);border-radius:24px;padding:24px;background:linear-gradient(135deg,rgba(19,33,58,.96),rgba(11,19,32,.96));box-shadow:var(--shadow);text-align:center;margin-bottom:24px;}"
    "h1{margin:0 0 8px;font-size:2rem;line-height:1.2;letter-spacing:-.03em;}"
    ".lead{margin:0;color:var(--muted);font-size:1rem;line-height:1.5;}"
    ".card{border:1px solid var(--line);border-radius:24px;background:linear-gradient(180deg,rgba(18,29,49,.92),rgba(13,20,34,.92));box-shadow:var(--shadow);padding:24px;}"
    ".field{margin-bottom:16px;}"
    "label{display:block;margin-bottom:8px;color:var(--muted);font-size:.85rem;text-transform:uppercase;letter-spacing:.08em;font-weight:600;}"
    "input[type=text],input[type=password]{display:block;inline-size:100%%;border:1px solid rgba(255,255,255,.12);background:rgba(255,255,255,.05);color:var(--text);border-radius:16px;padding:16px;font-size:16px;outline:none;transition:border-color .2s;}"
    "input:focus{border-color:var(--accent);}"
    "button{display:block;width:100%%;border:0;border-radius:16px;padding:16px;font-size:16px;font-weight:700;cursor:pointer;transition:transform .15s,opacity .15s;margin-bottom:12px;}"
    "button:active{transform:translateY(2px);}"
    "button.primary{color:#051018;background:linear-gradient(135deg,var(--accent),#c8fbff);}"
    "button.secondary{color:var(--text);background:transparent;border:1px solid var(--line);}"
    "#status{text-align:center;margin-top:16px;color:var(--accent);font-size:.9rem;min-height:20px;}"
    "</style></head><body><div class='shell'>"
    "<section class='hero'><h1>BMS Gateway</h1><p class='lead'>Connect your device to Wi-Fi</p></section>"
    "<section class='card'>"
    "<form id='wifi_form'>"
    "<div class='field'><label for='ssid'>Wi-Fi Name (SSID)</label><input id='ssid' type='text' required autocomplete='off' spellcheck='false'></div>"
    "<div class='field'><label for='pass'>Password</label><input id='pass' type='password'></div>"
    "<button type='submit' class='primary'>Connect & Reboot</button>"
    "<button type='button' class='secondary' onclick='clearWifi()'>Forget Network</button>"
    "</form><div id='status'></div></section></div>"
    "<script>"
    "const $ = id => document.getElementById(id);"
    "const status = $('status');"
    "$('wifi_form').onsubmit = async(e) => {"
    "  e.preventDefault();"
    "  status.innerText = 'Saving...';"
    "  const res = await fetch('/save', {method:'POST', body:new URLSearchParams({ssid:$('ssid').value, pass:$('pass').value})});"
    "  status.innerText = await res.text();"
    "};"
    "async function clearWifi(){"
    "  status.innerText = 'Clearing...';"
    "  const res = await fetch('/api/wifi/clear', {method:'DELETE'});"
    "  status.innerText = await res.text();"
    "}"
    "</script></body></html>");
  if (n < 0 || n >= (int) sizeof(s_index_html)) {
    s_index_html[0] = '\0';
  }
}

#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif
static void reply_index(struct mg_connection *c) {
  ota_config_t cfg = {0};
  (void) ota_cloud_get_config(&cfg);
  build_index_html(cfg);
  if (s_index_html[0] == '\0') {
    mg_http_reply(c, 500, "Content-Type: text/plain\r\n", "Index template too large\n");
    http_note("index", "render_fail", 500);
    return;
  }
  mg_http_reply(c, 200, "Content-Type: text/html; charset=utf-8\r\n", "%s", s_index_html);
  http_note("index", "ui", 200);
}

static esp_err_t read_manifest_url_from_body(struct mg_http_message *hm, char *url, size_t url_len) {
  int n = mg_http_get_var(&hm->body, "manifest_url", url, url_len);
  if (n <= 0) {
    n = mg_http_get_var(&hm->body, "url", url, url_len);
  }
  return n > 0 ? ESP_OK : ESP_ERR_INVALID_ARG;
}

static void handle_save(struct mg_connection *c, struct mg_http_message *hm) {
  if (mg_strcasecmp(hm->method, mg_str("POST")) != 0) {
    http_reply_text(c, 405, "Allow: POST\r\nContent-Type: text/plain\r\n", "wifi_save", "method_not_allowed", "Method not allowed\n");
    return;
  }

  char ssid[33] = {0};
  char pass[65] = {0};
  int ssid_len = mg_http_get_var(&hm->body, "ssid", ssid, sizeof(ssid));
  int pass_len = mg_http_get_var(&hm->body, "pass", pass, sizeof(pass));
  char validation_error[80] = {0};
  char detail[96];
  snprintf(detail, sizeof(detail), "ssid=%d pass=%d", ssid_len, pass_len);

  if (ssid_len <= 0 || pass_len < 0) {
    http_reply_text(c, 400, "Content-Type: text/plain\r\n", "wifi_save", detail, "Missing ssid or pass\n");
    return;
  }
  if (!gateway_wifi_validate_credentials(ssid, pass, validation_error, sizeof(validation_error))) {
    http_reply_text(c, 400, "Content-Type: text/plain\r\n", "wifi_save", detail, "%s\n", validation_error);
    return;
  }

  esp_err_t err = gateway_storage_save_wifi_settings(ssid, pass);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "gateway_storage_save_wifi_settings failed: %s", esp_err_to_name(err));
    http_reply_text(c, 500, "Content-Type: text/plain\r\n", "wifi_save", detail, "Failed to save WiFi settings\n");
    return;
  }

  http_reply_text(c, 200, "Content-Type: text/plain\r\n", "wifi_save", detail, "Saved. Rebooting to connect to %s...\n", ssid);
  schedule_restart();
}

static void handle_clear_wifi(struct mg_connection *c, struct mg_http_message *hm) {
  if (mg_strcasecmp(hm->method, mg_str("POST")) != 0 && mg_strcasecmp(hm->method, mg_str("DELETE")) != 0) {
    http_reply_text(c, 405, "Allow: POST, DELETE\r\nContent-Type: text/plain\r\n", "wifi_clear", "method_not_allowed", "Method not allowed\n");
    return;
  }

  esp_err_t err = gateway_storage_clear_wifi_settings();
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "gateway_storage_clear_wifi_settings failed: %s", esp_err_to_name(err));
    http_reply_text(c, 500, "Content-Type: text/plain\r\n", "wifi_clear", "nvs_clear_fail", "Failed to clear WiFi settings\n");
    return;
  }

  http_reply_text(c, 200, "Content-Type: text/plain\r\n", "wifi_clear", "cleared", "WiFi settings cleared. Rebooting...\n");
  schedule_restart();
}

static void handle_ota_config(struct mg_connection *c, struct mg_http_message *hm) {
  if (mg_strcasecmp(hm->method, mg_str("POST")) != 0) {
    http_reply_text(c, 405, "Allow: POST\r\nContent-Type: text/plain\r\n", "ota_config", "method_not_allowed", "Method not allowed\n");
    return;
  }

  ota_config_t cfg = {0};
  (void) ota_cloud_get_config(&cfg);

  char buf[512] = {0};
  char detail[96];
  if (mg_http_get_var(&hm->body, "manifest_url", buf, sizeof(buf)) > 0) {
    snprintf(cfg.manifest_url, sizeof(cfg.manifest_url), "%s", buf);
  }
  if (mg_http_get_var(&hm->body, "auto_check", buf, sizeof(buf)) > 0) cfg.auto_check = parse_truthy(buf);
  if (mg_http_get_var(&hm->body, "auto_flash", buf, sizeof(buf)) > 0) cfg.auto_flash = parse_truthy(buf);
  if (mg_http_get_var(&hm->body, "check_interval_sec", buf, sizeof(buf)) > 0) {
    uint32_t sec = (uint32_t) strtoul(buf, NULL, 10);
    if (sec > 0) cfg.check_interval_sec = sec;
  }
  snprintf(detail, sizeof(detail), "manifest=%zu interval=%u", strlen(cfg.manifest_url), (unsigned) cfg.check_interval_sec);

  esp_err_t err = ota_cloud_set_config(&cfg);
  if (err != ESP_OK) {
    http_reply_text(c, 400, "Content-Type: text/plain\r\n", "ota_config", detail, "Invalid OTA config\n");
    return;
  }
  http_reply_text(c, 200, "Content-Type: text/plain\r\n", "ota_config", detail, "OTA config saved\n");
}

static void handle_ota_check(struct mg_connection *c, struct mg_http_message *hm) {
  if (mg_strcasecmp(hm->method, mg_str("POST")) != 0) {
    http_reply_text(c, 405, "Allow: POST\r\nContent-Type: text/plain\r\n", "ota_check", "method_not_allowed", "Method not allowed\n");
    return;
  }

  char url[OTA_URL_MAX_LEN] = {0};
  if (read_manifest_url_from_body(hm, url, sizeof(url)) != ESP_OK) {
    http_reply_text(c, 400, "Content-Type: text/plain\r\n", "ota_check", "missing_url", "Missing manifest_url\n");
    return;
  }

  char detail[96];
  snprintf(detail, sizeof(detail), "manifest=%zu", strlen(url));
  esp_err_t err = ota_cloud_check_now(url, false);
  if (err == ESP_ERR_INVALID_STATE) {
    http_reply_text(c, 409, "Content-Type: text/plain\r\n", "ota_check", detail, "OTA busy\n");
    return;
  }
  if (err != ESP_OK) {
    http_reply_text(c, 400, "Content-Type: text/plain\r\n", "ota_check", detail, "Failed to start OTA check\n");
    return;
  }
  http_reply_text(c, 202, "Content-Type: text/plain\r\n", "ota_check", detail, "OTA check queued\n");
}

static void handle_ota_start(struct mg_connection *c, struct mg_http_message *hm) {
  if (mg_strcasecmp(hm->method, mg_str("POST")) != 0) {
    http_reply_text(c, 405, "Allow: POST\r\nContent-Type: text/plain\r\n", "ota_start", "method_not_allowed", "Method not allowed\n");
    return;
  }

  char url[OTA_URL_MAX_LEN] = {0};
  if (read_manifest_url_from_body(hm, url, sizeof(url)) != ESP_OK) {
    http_reply_text(c, 400, "Content-Type: text/plain\r\n", "ota_start", "missing_url", "Missing manifest_url\n");
    return;
  }

  char detail[96];
  snprintf(detail, sizeof(detail), "manifest=%zu", strlen(url));
  esp_err_t err = ota_cloud_start_now(url, false);
  if (err == ESP_ERR_INVALID_STATE) {
    http_reply_text(c, 409, "Content-Type: text/plain\r\n", "ota_start", detail, "OTA busy\n");
    return;
  }
  if (err != ESP_OK) {
    http_reply_text(c, 400, "Content-Type: text/plain\r\n", "ota_start", detail, "Failed to start OTA\n");
    return;
  }
  http_reply_text(c, 202, "Content-Type: text/plain\r\n", "ota_start", detail, "Cloud OTA queued\n");
}

static void handle_ota_flash(struct mg_connection *c, struct mg_http_message *hm) {
  if (mg_strcasecmp(hm->method, mg_str("POST")) != 0) {
    http_reply_text(c, 405, "Allow: POST\r\nContent-Type: text/plain\r\n", "ota_flash", "method_not_allowed", "Method not allowed\n");
    return;
  }
  (void) hm;
  esp_err_t err = ota_cloud_flash_staged_now();
  if (err == ESP_ERR_INVALID_STATE) {
    http_reply_text(c, 409, "Content-Type: text/plain\r\n", "ota_flash", "busy", "OTA busy\n");
    return;
  }
  if (err != ESP_OK) {
    http_reply_text(c, 400, "Content-Type: text/plain\r\n", "ota_flash", "flash_fail", "Failed to flash staged firmware\n");
    return;
  }
  http_reply_text(c, 202, "Content-Type: text/plain\r\n", "ota_flash", "queued", "Flash queued\n");
}

static void handle_ota_cancel(struct mg_connection *c, struct mg_http_message *hm) {
  if (mg_strcasecmp(hm->method, mg_str("POST")) != 0) {
    http_reply_text(c, 405, "Allow: POST\r\nContent-Type: text/plain\r\n", "ota_cancel", "method_not_allowed", "Method not allowed\n");
    return;
  }
  (void) hm;
  ota_cloud_cancel();
  http_reply_text(c, 202, "Content-Type: text/plain\r\n", "ota_cancel", "requested", "Cancel requested\n");
}

static void handle_stm32_ota(struct mg_connection *c, struct mg_http_message *hm) {
  if (mg_strcasecmp(hm->method, mg_str("POST")) != 0) {
    http_reply_text(c, 405, "Content-Type: text/plain\r\n", "stm32_local_ota", "method_not_allowed", "Method not allowed\n");
    return;
  }

  if (stm32_ota_is_in_progress()) {
    http_reply_text(c, 409, "Content-Type: text/plain\r\n", "stm32_local_ota", "busy", "OTA already in progress\n");
    return;
  }

  char q[32] = {0};
  uint32_t offset = 0;
  bool has_offset = read_query_u32(hm->query, "offset", &offset);
  bool final = false;
  if (mg_http_get_var(&hm->query, "final", q, sizeof(q)) > 0) {
    final = parse_truthy(q);
  }
  if (!has_offset) {
    final = true;
  }

  char detail[96];
  snprintf(detail, sizeof(detail), "offset=%u len=%u final=%d", (unsigned) offset, (unsigned) hm->body.len, final ? 1 : 0);

  size_t total = 0;
  size_t used = 0;
  if (gateway_storage_get_spiffs_info(&total, &used) == ESP_OK) {
    size_t free_bytes = total > used ? total - used : 0;
    if (hm->body.len > free_bytes) {
      http_reply_text(c, 413, "Content-Type: text/plain\r\n", "stm32_local_ota", detail, "Firmware too large for SPIFFS\n");
      return;
    }
  }

  if (has_offset) {
    if (offset == 0) {
      unlink("/spiffs/update.bin");
    } else {
      struct stat st = {0};
      if (stat("/spiffs/update.bin", &st) != 0 || (uint32_t) st.st_size != offset) {
        http_reply_text(c, 409, "Content-Type: text/plain\r\n", "stm32_local_ota", detail, "Upload offset mismatch\n");
        return;
      }
    }
  }

  FILE *f = fopen("/spiffs/update.bin", has_offset && offset > 0 ? "ab" : "wb");
  if (!f) {
    http_reply_text(c, 500, "Content-Type: text/plain\r\n", "stm32_local_ota", detail, "Failed to open SPIFFS file\n");
    return;
  }

  size_t written = fwrite(hm->body.buf, 1, hm->body.len, f);
  fclose(f);
  if (written != hm->body.len) {
    unlink("/spiffs/update.bin");
    http_reply_text(c, 500, "Content-Type: text/plain\r\n", "stm32_local_ota", detail, "Failed to write file to SPIFFS\n");
    return;
  }

  if (!final) {
    http_reply_text(c, 202, "Content-Type: text/plain\r\n", "stm32_local_chunk", detail, "Chunk accepted\n");
    return;
  }

  if (!stm32_ota_start_update("/spiffs/update.bin")) {
    unlink("/spiffs/update.bin");
    http_reply_text(c, 500, "Content-Type: text/plain\r\n", "stm32_local_ota", detail, "Failed to create OTA task\n");
    return;
  }

  if (ota_cloud_mark_staged("/spiffs/update.bin") != ESP_OK) {
    ESP_LOGW(TAG, "ota_cloud_mark_staged failed after local upload");
  }

  http_reply_text(c, 202, "Content-Type: text/plain\r\n", "stm32_local_ota", detail, "Firmware staged. Flashing STM32...\n");
}

static void handle_stm32_ota_cloud(struct mg_connection *c, struct mg_http_message *hm) {
  handle_ota_start(c, hm);
}

static void http_handler(struct mg_connection *c, int ev, void *ev_data) {
  if (ev != MG_EV_HTTP_MSG) return;

  struct mg_http_message *hm = (struct mg_http_message *) ev_data;
  http_touch(hm);

  if (mg_match(hm->uri, mg_str("/"), NULL)) {
    reply_index(c);
  } else if (mg_match(hm->uri, mg_str("/save"), NULL) || mg_match(hm->uri, mg_str("/api/wifi/config"), NULL)) {
    handle_save(c, hm);
  } else if (mg_match(hm->uri, mg_str("/api/wifi/clear"), NULL)) {
    handle_clear_wifi(c, hm);
  } else if (mg_match(hm->uri, mg_str("/api/status"), NULL) || mg_match(hm->uri, mg_str("/api/ota/status"), NULL) || mg_match(hm->uri, mg_str("/status"), NULL) || mg_match(hm->uri, mg_str("/api/http/status"), NULL)) {
    reply_status(c);
    http_note("status", "json", 200);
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
    if (hm->uri.len >= 5 && memcmp(hm->uri.buf, "/api/", 5) == 0) {
      mg_http_reply(c, 404, "Content-Type: text/plain\r\n", "Not found\n");
      http_note("api_unknown", "404", 404);
    } else {
      mg_http_reply(c, 302, "Location: http://192.168.4.1/\r\n", "");
      http_note("redirect", "captured", 302);
    }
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

esp_err_t gateway_web_init(void) {
  if (s_initialized) {
    return ESP_OK;
  }

  BaseType_t task_ok = xTaskCreate(mongoose_task, "gateway_web", 8192, NULL, 5, NULL);
  if (task_ok != pdPASS) {
    ESP_LOGE(TAG, "Failed to create gateway_web task");
    return ESP_FAIL;
  }

  s_initialized = true;
  return ESP_OK;
}




