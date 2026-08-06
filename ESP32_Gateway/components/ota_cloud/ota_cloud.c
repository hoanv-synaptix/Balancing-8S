#include "ota_cloud.h"

#include "mongoose.h"
#include "stm32_ota.h"
#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_spiffs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "mbedtls/sha256.h"
#include "sys_config.h"
#include "nvs.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

static const char *TAG = "ota_cloud";

#define OTA_NVS_NAMESPACE "ota"
#define OTA_KEY_AUTO_CHECK "auto_check"
#define OTA_KEY_AUTO_FLASH "auto_flash"
#define OTA_KEY_CHECK_INTERVAL "chk_intvl_sec"
#define OTA_KEY_MANIFEST_URL "manifest_url"
#define OTA_KEY_CURRENT_VERSION "current_ver"
#define OTA_KEY_CURRENT_LABEL "current_lbl"
#define OTA_KEY_PENDING_FLASH "pending_flash"
#define OTA_KEY_LAST_FAILED_VERSION "last_failed_ver"
#define OTA_KEY_LAST_FAILED_MS "last_failed_ms"

#define OTA_FINAL_PATH "/spiffs/update.bin"
#define OTA_PARTIAL_PATH "/spiffs/update.bin.part"
#define OTA_MANIFEST_MAX_BYTES 8192
#define OTA_DOWNLOAD_CHUNK 4096
#define OTA_SCHEDULER_POLL_MS 5000
#define OTA_DEFAULT_CHECK_INTERVAL_SEC 3600
#define OTA_FAILED_RETRY_COOLDOWN_MS (24ULL * 60ULL * 60ULL * 1000ULL)
#define OTA_MANIFEST_SCHEMA_EXPECTED "ota-manifest-v1"

static bool file_exists(const char *path) {
    FILE *f = fopen(path, "r");
    if (f) {
        fclose(f);
        return true;
    }
    return false;
}

typedef enum {
    OTA_JOB_CHECK = 0,
    OTA_JOB_START,
    OTA_JOB_FLASH,
} ota_job_type_t;

typedef struct {
    char schema[32];
    int32_t version_code;
    char version_label[OTA_VERSION_LABEL_MAX_LEN];
    char firmware_url[OTA_URL_MAX_LEN];
    uint32_t firmware_size;
    char firmware_sha256[65];
} ota_manifest_t;

typedef struct {
    ota_job_type_t type;
    bool force;
    char manifest_url[OTA_URL_MAX_LEN];
} ota_job_t;

static SemaphoreHandle_t s_mutex;
static ota_config_t s_cfg;
static ota_status_t s_status;
static bool s_initialized;
static TaskHandle_t s_scheduler_task;
static uint64_t s_next_check_at_ms;
static uint32_t s_last_failed_version_code;
static uint64_t s_last_failed_ms;
static esp_err_t ota_enqueue_job(ota_job_type_t type, const char *manifest_url, bool force);
esp_err_t ota_cloud_check_now(const char *manifest_url, bool force);

static void lock_ctx(void) { if (s_mutex) xSemaphoreTake(s_mutex, portMAX_DELAY); }
static void unlock_ctx(void) { if (s_mutex) xSemaphoreGive(s_mutex); }

static void safe_copy(char *dst, size_t len, const char *src) {
    if (len == 0) return;
    snprintf(dst, len, "%s", src ? src : "");
}

static void set_error_locked(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(s_status.last_error, sizeof(s_status.last_error), fmt, ap);
    va_end(ap);
}

static void clear_error_locked(void) {
    s_status.last_error[0] = '\0';
}

static bool is_private_host(const char *host) {
    if (!host || !host[0]) return false;
    if (strcasecmp(host, "localhost") == 0 || strcasecmp(host, "127.0.0.1") == 0 || strcasecmp(host, "::1") == 0) return true;
    if (strncmp(host, "10.", 3) == 0 || strncmp(host, "192.168.", 8) == 0) return true;
    if (strncmp(host, "172.", 4) == 0) {
        int a = 0, b = 0;
        if (sscanf(host, "172.%d.%d", &a, &b) == 2 && a >= 16 && a <= 31) return true;
    }
    return false;
}

static bool host_allowlisted(struct mg_str host) {
    static const char *const allowed[] = {
        "github.com",
        "githubusercontent.com",
        "raw.githubusercontent.com",
        "release-assets.githubusercontent.com",
        "objects.githubusercontent.com",
        "localhost",
        "127.0.0.1",
        "::1",
    };
    char buf[256];
    if (!host.buf || host.len == 0) return false;

    size_t n = host.len < sizeof(buf) - 1 ? host.len : sizeof(buf) - 1;
    memcpy(buf, host.buf, n);
    buf[n] = '\0';

    if (is_private_host(buf)) return true;

    for (size_t i = 0; i < sizeof(allowed) / sizeof(allowed[0]); i++) {
        size_t alen = strlen(allowed[i]);
        if (strcasecmp(buf, allowed[i]) == 0) return true;
        if (n > alen && strcasecmp(buf + (n - alen), allowed[i]) == 0 && buf[n - alen - 1] == '.') return true;
    }
    return false;
}

static esp_err_t validate_url(const char *url, bool allow_http_local) {
    if (!url || !url[0]) return ESP_ERR_INVALID_ARG;
    struct mg_str host = mg_url_host(url);
    if (!host.buf || host.len == 0) return ESP_ERR_INVALID_ARG;

    char host_buf[256];
    size_t n = host.len < sizeof(host_buf) - 1 ? host.len : sizeof(host_buf) - 1;
    memcpy(host_buf, host.buf, n);
    host_buf[n] = '\0';

    bool is_ssl = mg_url_is_ssl(url) != 0;
    if (!is_ssl && !(allow_http_local && is_private_host(host_buf))) return ESP_ERR_INVALID_ARG;
    if (!host_allowlisted(host)) return ESP_ERR_INVALID_ARG;
    return ESP_OK;
}

static esp_err_t save_cfg_locked(void) {
    nvs_handle_t nvs;
    esp_err_t err = nvs_open(OTA_NVS_NAMESPACE, NVS_READWRITE, &nvs);
    if (err != ESP_OK) return err;

    err = nvs_set_u8(nvs, OTA_KEY_AUTO_CHECK, s_cfg.auto_check ? 1 : 0);
    if (err == ESP_OK) err = nvs_set_u8(nvs, OTA_KEY_AUTO_FLASH, s_cfg.auto_flash ? 1 : 0);
    if (err == ESP_OK) err = nvs_set_u32(nvs, OTA_KEY_CHECK_INTERVAL, s_cfg.check_interval_sec);
    if (err == ESP_OK) err = nvs_set_str(nvs, OTA_KEY_MANIFEST_URL, s_cfg.manifest_url);
    if (err == ESP_OK) err = nvs_set_i32(nvs, OTA_KEY_CURRENT_VERSION, s_status.current_version_code);
    if (err == ESP_OK) err = nvs_set_str(nvs, OTA_KEY_CURRENT_LABEL, s_status.current_version_label);
    if (err == ESP_OK) err = nvs_set_u8(nvs, OTA_KEY_PENDING_FLASH, s_status.pending_flash ? 1 : 0);
    if (err == ESP_OK) err = nvs_set_u32(nvs, OTA_KEY_LAST_FAILED_VERSION, s_last_failed_version_code);
    if (err == ESP_OK) err = nvs_set_u64(nvs, OTA_KEY_LAST_FAILED_MS, s_last_failed_ms);
    if (err == ESP_OK) err = nvs_commit(nvs);
    nvs_close(nvs);
    return err;
}

static esp_err_t load_state_locked(void) {
    memset(&s_cfg, 0, sizeof(s_cfg));
    memset(&s_status, 0, sizeof(s_status));

    // Always set defaults FIRST before reading NVS
    s_cfg.auto_check = true;
    s_cfg.auto_flash = true;
    s_cfg.check_interval_sec = OTA_DEFAULT_CHECK_INTERVAL_SEC;
    safe_copy(s_cfg.manifest_url, sizeof(s_cfg.manifest_url), CONFIG_OTA_MANIFEST_URL);
    safe_copy(s_status.current_version_label, sizeof(s_status.current_version_label), "0.0.0");

    nvs_handle_t nvs;
    esp_err_t err = nvs_open(OTA_NVS_NAMESPACE, NVS_READONLY, &nvs);
    if (err == ESP_ERR_NVS_NOT_FOUND) {
        // NVS namespace doesn't exist yet - use defaults, that's fine
        ESP_LOGI(TAG, "No OTA NVS config found, using defaults. manifest=%s", s_cfg.manifest_url);
        return ESP_OK;
    }
    if (err != ESP_OK) return err;

    uint8_t pending = 0;
    uint32_t interval = OTA_DEFAULT_CHECK_INTERVAL_SEC;
    int32_t current_version = 0;
    size_t len = sizeof(s_cfg.manifest_url);
    size_t lbl_len = sizeof(s_status.current_version_label);

    // Force auto check and flash to true regardless of NVS
    s_cfg.auto_check = true;
    s_cfg.auto_flash = true;
    if (nvs_get_u32(nvs, OTA_KEY_CHECK_INTERVAL, &interval) == ESP_OK && interval > 0) s_cfg.check_interval_sec = interval;
    // Only override manifest URL from NVS if it's non-empty
    char nvs_url[sizeof(s_cfg.manifest_url)] = {0};
    size_t nvs_url_len = sizeof(nvs_url);
    if (nvs_get_str(nvs, OTA_KEY_MANIFEST_URL, nvs_url, &nvs_url_len) == ESP_OK && nvs_url[0] != '\0') {
        safe_copy(s_cfg.manifest_url, sizeof(s_cfg.manifest_url), nvs_url);
    }
    // else keep the default CONFIG_OTA_MANIFEST_URL already set above

    if (nvs_get_i32(nvs, OTA_KEY_CURRENT_VERSION, &current_version) == ESP_OK) s_status.current_version_code = current_version;
    if (nvs_get_str(nvs, OTA_KEY_CURRENT_LABEL, s_status.current_version_label, &lbl_len) != ESP_OK) {
        safe_copy(s_status.current_version_label, sizeof(s_status.current_version_label), "0.0.0");
    }
    if (nvs_get_u8(nvs, OTA_KEY_PENDING_FLASH, &pending) == ESP_OK) s_status.pending_flash = pending != 0;
    nvs_get_u32(nvs, OTA_KEY_LAST_FAILED_VERSION, &s_last_failed_version_code);
    nvs_get_u64(nvs, OTA_KEY_LAST_FAILED_MS, &s_last_failed_ms);
    nvs_close(nvs);

    s_status.auto_check = s_cfg.auto_check;
    s_status.auto_flash = s_cfg.auto_flash;
    s_status.check_interval_sec = s_cfg.check_interval_sec;
    safe_copy(s_status.manifest_url, sizeof(s_status.manifest_url), s_cfg.manifest_url);
    return ESP_OK;
}

static esp_err_t parse_manifest(const char *json, ota_manifest_t *m) {
    if (!json || !m) return ESP_ERR_INVALID_ARG;
    memset(m, 0, sizeof(*m));

    struct mg_str body = mg_str(json);
    char *schema = mg_json_get_str(body, "$.schema");
    if (!schema) {
        ESP_LOGW(TAG, "Manifest schema missing");
        return ESP_ERR_INVALID_ARG;
    }
    safe_copy(m->schema, sizeof(m->schema), schema);
    mg_free(schema);

    if (strcmp(m->schema, OTA_MANIFEST_SCHEMA_EXPECTED) != 0) {
        ESP_LOGW(TAG, "Unexpected manifest schema: %s", m->schema);
        return ESP_ERR_INVALID_ARG;
    }

    m->version_code = (int32_t) mg_json_get_long(body, "$.version_code", -1);
    char *version_label = mg_json_get_str(body, "$.version_label");
    if (version_label) {
        safe_copy(m->version_label, sizeof(m->version_label), version_label);
        mg_free(version_label);
    }
    char *firmware_url = mg_json_get_str(body, "$.firmware_url");
    if (firmware_url) {
        safe_copy(m->firmware_url, sizeof(m->firmware_url), firmware_url);
        mg_free(firmware_url);
    }
    int64_t firmware_size = mg_json_get_long(body, "$.firmware_size", -1);
    if (firmware_size < 0 || firmware_size > (int64_t) UINT32_MAX) {
        return ESP_ERR_INVALID_ARG;
    }
    m->firmware_size = (uint32_t) firmware_size;
    char *sha = mg_json_get_str(body, "$.firmware_sha256");
    if (sha) {
        safe_copy(m->firmware_sha256, sizeof(m->firmware_sha256), sha);
        mg_free(sha);
    }

    if (m->version_code < 0 || m->version_label[0] == '\0' || m->firmware_url[0] == '\0' ||
        m->firmware_size == 0 || strlen(m->firmware_sha256) != 64) {
        return ESP_ERR_INVALID_ARG;
    }
    for (size_t i = 0; i < 64; i++) {
        if (!isxdigit((unsigned char) m->firmware_sha256[i])) return ESP_ERR_INVALID_ARG;
    }
    return ESP_OK;
}

static esp_err_t create_http_client(const char *url, const char *accept, esp_http_client_handle_t *out) {
    if (!out) return ESP_ERR_INVALID_ARG;
    esp_err_t err = validate_url(url, true);
    if (err != ESP_OK) return err;

    esp_http_client_config_t cfg = {
        .url = url,
        .timeout_ms = 15000,
        .disable_auto_redirect = false,
        .max_redirection_count = 3,
        .buffer_size = OTA_DOWNLOAD_CHUNK,
        .keep_alive_enable = true,
        .crt_bundle_attach = esp_crt_bundle_attach,
    };

    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    if (!client) return ESP_ERR_NO_MEM;

    if (accept) esp_http_client_set_header(client, "Accept", accept);

    err = esp_http_client_open(client, 0);
    if (err != ESP_OK) {
        esp_http_client_cleanup(client);
        return err;
    }

    int64_t content_length = esp_http_client_fetch_headers(client);
    if (content_length < 0) {
        esp_http_client_cleanup(client);
        return ESP_FAIL;
    }

    char final_url[OTA_URL_MAX_LEN] = {0};
    if (esp_http_client_get_url(client, final_url, sizeof(final_url)) == ESP_OK) {
        if (validate_url(final_url, true) != ESP_OK) {
            ESP_LOGE(TAG, "Redirect target rejected: %s", final_url);
            esp_http_client_cleanup(client);
            return ESP_ERR_INVALID_ARG;
        }
    }

    if (esp_http_client_get_status_code(client) != 200) {
        ESP_LOGE(TAG, "Unexpected HTTP status for %s", url);
        esp_http_client_cleanup(client);
        return ESP_FAIL;
    }

    *out = client;
    return ESP_OK;
}

static esp_err_t fetch_text(const char *url, char **out_body, size_t *out_len) {
    if (!out_body || !out_len) return ESP_ERR_INVALID_ARG;
    *out_body = NULL;
    *out_len = 0;

    esp_http_client_handle_t client = NULL;
    esp_err_t err = create_http_client(url, "application/json, text/plain;q=0.9, */*;q=0.8", &client);
    if (err != ESP_OK) return err;

    const char *content_type = NULL;
    esp_http_client_get_header(client, "Content-Type", (char **) &content_type);
    if (content_type && strcasestr(content_type, "text/html")) {
        ESP_LOGE(TAG, "Manifest content type rejected: %s", content_type);
        esp_http_client_cleanup(client);
        return ESP_ERR_INVALID_RESPONSE;
    }

    char *body = (char *) calloc(1, OTA_MANIFEST_MAX_BYTES + 1);
    if (!body) {
        esp_http_client_cleanup(client);
        return ESP_ERR_NO_MEM;
    }

    size_t total = 0;
    while (1) {
        if (s_status.cancel_requested) {
            free(body);
            esp_http_client_cleanup(client);
            return ESP_ERR_INVALID_STATE;
        }

        int n = esp_http_client_read(client, body + total, (int) OTA_MANIFEST_MAX_BYTES - (int) total);
        if (n < 0) {
            free(body);
            esp_http_client_cleanup(client);
            return ESP_FAIL;
        }
        if (n == 0) break;
        total += (size_t) n;
        if (total >= OTA_MANIFEST_MAX_BYTES) {
            free(body);
            esp_http_client_cleanup(client);
            return ESP_ERR_INVALID_SIZE;
        }
    }

    body[total] = '\0';

    // Strip UTF-8 BOM if present
    if (total >= 3 && (unsigned char)body[0] == 0xEF && (unsigned char)body[1] == 0xBB && (unsigned char)body[2] == 0xBF) {
        memmove(body, body + 3, total - 2); // Shift including null terminator
        total -= 3;
    }

    *out_body = body;
    *out_len = total;
    esp_http_client_cleanup(client);
    return ESP_OK;
}

static void bytes_to_hex(const unsigned char *in, size_t len, char *out, size_t out_len) {
    size_t need = (len * 2) + 1;
    if (out_len < need) return;
    for (size_t i = 0; i < len; i++) {
        snprintf(&out[i * 2], 3, "%02x", in[i]);
    }
    out[len * 2] = '\0';
}

static esp_err_t download_firmware(const ota_manifest_t *m) {
    if (!m) return ESP_ERR_INVALID_ARG;
    esp_err_t err = validate_url(m->firmware_url, true);
    if (err != ESP_OK) return err;

    unlink(OTA_PARTIAL_PATH);
    unlink(OTA_FINAL_PATH);

    lock_ctx();
    s_status.pending_flash = false;
    (void) save_cfg_locked();
    unlock_ctx();

    size_t total = 0, used = 0;
    err = esp_spiffs_info(NULL, &total, &used);
    if (err != ESP_OK) return err;

    size_t free_bytes = (total > used) ? (total - used) : 0;
    size_t reserve = OTA_DOWNLOAD_CHUNK * 2U;
    if ((size_t) m->firmware_size + reserve > free_bytes) {
        ESP_LOGE(TAG, "Not enough SPIFFS space: need=%lu free=%lu", (unsigned long) m->firmware_size, (unsigned long) free_bytes);
        return ESP_ERR_NO_MEM;
    }

    esp_http_client_handle_t client = NULL;
    err = create_http_client(m->firmware_url, "application/octet-stream", &client);
    if (err != ESP_OK) return err;

    const char *content_type = NULL;
    esp_http_client_get_header(client, "Content-Type", (char **) &content_type);
    if (content_type && (strcasestr(content_type, "text/html") || strcasestr(content_type, "text/plain"))) {
        ESP_LOGE(TAG, "Firmware content type rejected: %s", content_type);
        esp_http_client_cleanup(client);
        return ESP_ERR_INVALID_RESPONSE;
    }

    int64_t content_length = esp_http_client_get_content_length(client);
    if (content_length > 0 && (uint32_t) content_length != m->firmware_size) {
        ESP_LOGE(TAG, "Content length mismatch: http=%ld manifest=%lu", (long) content_length, (unsigned long) m->firmware_size);
        esp_http_client_cleanup(client);
        return ESP_ERR_INVALID_SIZE;
    }

    FILE *fp = fopen(OTA_FINAL_PATH, "wb");
    if (!fp) {
        esp_http_client_cleanup(client);
        return ESP_FAIL;
    }

    mbedtls_sha256_context sha;
    unsigned char digest[32] = {0};
    char digest_hex[65] = {0};
    mbedtls_sha256_init(&sha);
    if (mbedtls_sha256_starts(&sha, 0) != 0) {
        fclose(fp);
        unlink(OTA_FINAL_PATH);
        esp_http_client_cleanup(client);
        mbedtls_sha256_free(&sha);
        return ESP_FAIL;
    }

    uint8_t buf[OTA_DOWNLOAD_CHUNK];
    uint32_t written = 0;
    while (written < m->firmware_size) {
        if (s_status.cancel_requested) {
            fclose(fp);
            unlink(OTA_FINAL_PATH);
            esp_http_client_cleanup(client);
            mbedtls_sha256_free(&sha);
            return ESP_ERR_INVALID_STATE;
        }

        size_t want = m->firmware_size - written;
        if (want > sizeof(buf)) want = sizeof(buf);
        int n = esp_http_client_read(client, (char *) buf, (int) want);
        if (n <= 0) {
            ESP_LOGE(TAG, "HTTP read failed at %lu", (unsigned long) written);
            fclose(fp);
            unlink(OTA_FINAL_PATH);
            esp_http_client_cleanup(client);
            mbedtls_sha256_free(&sha);
            return ESP_FAIL;
        }

        if (fwrite(buf, 1, (size_t) n, fp) != (size_t) n) {
            ESP_LOGE(TAG, "SPIFFS write failed at %lu", (unsigned long) written);
            fclose(fp);
            unlink(OTA_FINAL_PATH);
            esp_http_client_cleanup(client);
            mbedtls_sha256_free(&sha);
            return ESP_FAIL;
        }

        if (mbedtls_sha256_update(&sha, buf, (size_t) n) != 0) {
            fclose(fp);
            unlink(OTA_FINAL_PATH);
            esp_http_client_cleanup(client);
            mbedtls_sha256_free(&sha);
            return ESP_FAIL;
        }

        written += (uint32_t) n;
        lock_ctx();
        s_status.bytes_done = written;
        s_status.bytes_total = m->firmware_size;
        unlock_ctx();
    }

    if (mbedtls_sha256_finish(&sha, digest) != 0) {
        fclose(fp);
        unlink(OTA_FINAL_PATH);
        esp_http_client_cleanup(client);
        mbedtls_sha256_free(&sha);
        return ESP_FAIL;
    }
    mbedtls_sha256_free(&sha);
    bytes_to_hex(digest, sizeof(digest), digest_hex, sizeof(digest_hex));

    if (strcasecmp(digest_hex, m->firmware_sha256) != 0) {
        ESP_LOGE(TAG, "SHA256 mismatch: got=%s expected=%s", digest_hex, m->firmware_sha256);
        fclose(fp);
        unlink(OTA_FINAL_PATH);
        esp_http_client_cleanup(client);
        return ESP_ERR_INVALID_CRC;
    }

    fflush(fp);
    fclose(fp);
    esp_http_client_cleanup(client);
    return ESP_OK;
}

static bool should_skip_version(const ota_manifest_t *m, bool force) {
    if (force) return false;
    ESP_LOGI("ota_cloud", "Version check: current=%ld, manifest=%ld", 
             (long)s_status.current_version_code, (long)m->version_code);
    if (m->version_code <= s_status.current_version_code) {
        ESP_LOGW("ota_cloud", "Skipping: manifest version is not newer than current");
        return true;
    }
    if (s_last_failed_version_code == (uint32_t) m->version_code && s_last_failed_ms != 0) {
        uint64_t now = mg_millis();
        if (now >= s_last_failed_ms && (now - s_last_failed_ms) < OTA_FAILED_RETRY_COOLDOWN_MS) return true;
    }
    return false;
}

static esp_err_t stage_pending_locked(const char *filepath) {
    if (!filepath || filepath[0] == '\0') return ESP_ERR_INVALID_ARG;
    if (!file_exists(filepath)) return ESP_ERR_NOT_FOUND;
    s_status.pending_flash = true;
    s_status.state = OTA_STATE_WAITING_BOOTLOADER;
    clear_error_locked();
    return save_cfg_locked();
}

static esp_err_t flash_staged_locked(void) {
    if (!file_exists(OTA_FINAL_PATH)) return ESP_ERR_NOT_FOUND;

    s_status.cancel_requested = false;
    s_status.state = OTA_STATE_FLASHING;
    clear_error_locked();

    bool ok = stm32_ota_start_update(OTA_FINAL_PATH);
    if (!ok) {
        s_status.busy = false;
        s_status.state = OTA_STATE_FAILED;
        set_error_locked("Failed to create STM32 OTA task");
        return ESP_FAIL;
    }

    return ESP_OK;
}

static esp_err_t fetch_manifest_from_url(const char *url, ota_manifest_t *manifest) {
    char *body = NULL;
    size_t body_len = 0;
    esp_err_t err = fetch_text(url, &body, &body_len);
    if (err != ESP_OK) return err;

    err = parse_manifest(body, manifest);
    free(body);
    return err;
}

static void ota_job_task(void *arg) {
    ota_job_t job = *(ota_job_t *) arg;
    free(arg);

    if (job.type == OTA_JOB_FLASH) {
        lock_ctx();
        if (!file_exists(OTA_FINAL_PATH)) {
            s_status.busy = false;
            s_status.state = OTA_STATE_FAILED;
            set_error_locked("Staged firmware missing");
            unlock_ctx();
            vTaskDelete(NULL);
            return;
        }
        s_status.state = OTA_STATE_FLASHING;
        unlock_ctx();

        lock_ctx();
        (void) flash_staged_locked();
        unlock_ctx();
        vTaskDelete(NULL);
        return;
    }

    ota_manifest_t manifest = {0};
    lock_ctx();
    s_status.state = OTA_STATE_DOWNLOADING_MANIFEST;
    unlock_ctx();

    esp_err_t err = fetch_manifest_from_url(job.manifest_url, &manifest);
    if (err != ESP_OK) {
        lock_ctx();
        s_status.busy = false;
        if (err == ESP_ERR_INVALID_STATE && s_status.cancel_requested) {
            s_status.state = OTA_STATE_CANCELED;
            s_status.cancel_requested = false;
        } else {
            s_status.state = OTA_STATE_FAILED;
            set_error_locked("Manifest fetch failed: %s", esp_err_to_name(err));
            ESP_LOGE(TAG, "Manifest fetch failed: %s", esp_err_to_name(err));
        }
        unlock_ctx();
        vTaskDelete(NULL);
        return;
    }

    lock_ctx();
    s_status.target_version_code = manifest.version_code;
    safe_copy(s_status.target_version_label, sizeof(s_status.target_version_label), manifest.version_label);
    safe_copy(s_status.firmware_url, sizeof(s_status.firmware_url), manifest.firmware_url);
    clear_error_locked();
    unlock_ctx();

    bool skip = false;
    lock_ctx();
    skip = should_skip_version(&manifest, job.force);
    unlock_ctx();
    if (skip) {
        lock_ctx();
        s_status.busy = false;
        s_status.state = OTA_STATE_IDLE;
        unlock_ctx();
        vTaskDelete(NULL);
        return;
    }

    if (job.type == OTA_JOB_CHECK && !s_cfg.auto_flash) {
        lock_ctx();
        s_status.busy = false;
        s_status.state = OTA_STATE_IDLE;
        unlock_ctx();
        vTaskDelete(NULL);
        return;
    }

    bool need_download = true;
    lock_ctx();
    if (s_status.pending_flash && s_status.target_version_code == manifest.version_code && file_exists(OTA_FINAL_PATH)) {
        need_download = false;
        s_status.bytes_done = manifest.firmware_size;
        s_status.bytes_total = manifest.firmware_size;
    } else {
        s_status.state = OTA_STATE_DOWNLOADING_BIN;
    }
    unlock_ctx();

    if (need_download) {
        err = download_firmware(&manifest);
    } else {
        err = ESP_OK;
    }

    if (err != ESP_OK) {
        lock_ctx();
        s_status.busy = false;
        if (err == ESP_ERR_INVALID_STATE && s_status.cancel_requested) {
            s_status.state = OTA_STATE_CANCELED;
            s_status.cancel_requested = false;
        } else {
            s_status.state = OTA_STATE_FAILED;
            set_error_locked("Download failed: %s", esp_err_to_name(err));
            ESP_LOGE(TAG, "Download failed: %s", esp_err_to_name(err));
        }
        unlock_ctx();
        vTaskDelete(NULL);
        return;
    }

    lock_ctx();
    if (s_status.cancel_requested) {
        s_status.busy = false;
        s_status.cancel_requested = false;
        s_status.state = OTA_STATE_CANCELED;
        unlock_ctx();
        vTaskDelete(NULL);
        return;
    }
    s_status.state = OTA_STATE_STAGING;
    err = stage_pending_locked(OTA_FINAL_PATH);
    unlock_ctx();
    if (err != ESP_OK) {
        lock_ctx();
        s_status.busy = false;
        s_status.state = OTA_STATE_FAILED;
        set_error_locked("Stage failed: %s", esp_err_to_name(err));
        ESP_LOGE(TAG, "Stage failed: %s", esp_err_to_name(err));
        unlock_ctx();
        vTaskDelete(NULL);
        return;
    }

    if (s_cfg.auto_flash) {
        lock_ctx();
        if (s_status.cancel_requested) {
            s_status.busy = false;
            s_status.cancel_requested = false;
            s_status.state = OTA_STATE_CANCELED;
            unlock_ctx();
            vTaskDelete(NULL);
            return;
        }
        err = flash_staged_locked();
        unlock_ctx();
        if (err != ESP_OK) {
            lock_ctx();
            s_status.busy = false;
            ESP_LOGE(TAG, "flash_staged_locked failed!");
            unlock_ctx();
        } else {
            ESP_LOGI(TAG, "Download & flash prep completed successfully");
        }
        vTaskDelete(NULL);
        return;
    }

    lock_ctx();
    s_status.busy = false;
    s_status.state = OTA_STATE_WAITING_BOOTLOADER;
    (void) save_cfg_locked();
    unlock_ctx();
    vTaskDelete(NULL);
}

static void ota_scheduler_task(void *arg) {
    (void) arg;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(OTA_SCHEDULER_POLL_MS));

        char manifest_url[OTA_URL_MAX_LEN] = {0};
        bool do_check = false;
        lock_ctx();
        bool ready = s_cfg.auto_check && s_status.sta_connected && !s_status.busy && s_cfg.manifest_url[0] != '\0';
        uint64_t now = mg_millis();
        if (ready && (s_next_check_at_ms == 0 || now >= s_next_check_at_ms)) {
            safe_copy(manifest_url, sizeof(manifest_url), s_cfg.manifest_url);
            s_next_check_at_ms = now + (uint64_t) s_cfg.check_interval_sec * 1000ULL;
            do_check = true;
        }
        unlock_ctx();

        if (do_check) {
            ESP_LOGI(TAG, "Auto-check manifest: %s", manifest_url);
            (void) ota_cloud_check_now(manifest_url, false);
        }
    }
}
static esp_err_t ota_enqueue_job(ota_job_type_t type, const char *manifest_url, bool force) {
    if (!s_initialized) return ESP_ERR_INVALID_STATE;

    char url_buf[OTA_URL_MAX_LEN] = {0};
    lock_ctx();
    if (s_status.busy) {
        unlock_ctx();
        return ESP_ERR_INVALID_STATE;
    }

    if (type != OTA_JOB_FLASH) {
        if (manifest_url && manifest_url[0]) {
            safe_copy(url_buf, sizeof(url_buf), manifest_url);
        } else {
            safe_copy(url_buf, sizeof(url_buf), s_cfg.manifest_url);
        }
        if (url_buf[0] == '\0') {
            unlock_ctx();
            return ESP_ERR_INVALID_ARG;
        }
        safe_copy(s_status.manifest_url, sizeof(s_status.manifest_url), url_buf);
        s_status.firmware_url[0] = '\0';
        s_status.bytes_done = 0;
        s_status.bytes_total = 0;
        s_status.cancel_requested = false;
        s_status.busy = true;
        s_status.state = OTA_STATE_CHECKING;
        clear_error_locked();
        if (s_cfg.auto_check && s_cfg.check_interval_sec > 0) {
            s_next_check_at_ms = mg_millis() + (uint64_t) s_cfg.check_interval_sec * 1000ULL;
        }
    } else {
        s_status.busy = true;
        s_status.cancel_requested = false;
        s_status.state = OTA_STATE_FLASHING;
        clear_error_locked();
    }
    unlock_ctx();

    ota_job_t *job = (ota_job_t *) calloc(1, sizeof(*job));
    if (!job) {
        lock_ctx();
        s_status.busy = false;
        s_status.state = OTA_STATE_FAILED;
        set_error_locked("Out of memory");
        unlock_ctx();
        return ESP_ERR_NO_MEM;
    }

    job->type = type;
    job->force = force;
    safe_copy(job->manifest_url, sizeof(job->manifest_url), url_buf);

    BaseType_t ok = xTaskCreate(ota_job_task, "ota_cloud_job", 12288, job, 5, NULL);
    if (ok != pdPASS) {
        free(job);
        lock_ctx();
        s_status.busy = false;
        s_status.state = OTA_STATE_FAILED;
        set_error_locked("Failed to start OTA task");
        unlock_ctx();
        return ESP_FAIL;
    }

    return ESP_OK;
}

const char *ota_cloud_state_name(ota_state_t state) {
    switch (state) {
        case OTA_STATE_IDLE: return "IDLE";
        case OTA_STATE_CHECKING: return "CHECKING";
        case OTA_STATE_DOWNLOADING_MANIFEST: return "DOWNLOADING_MANIFEST";
        case OTA_STATE_DOWNLOADING_BIN: return "DOWNLOADING_BIN";
        case OTA_STATE_VERIFYING: return "VERIFYING";
        case OTA_STATE_STAGING: return "STAGING";
        case OTA_STATE_FLASHING: return "FLASHING";
        case OTA_STATE_SUCCESS: return "SUCCESS";
        case OTA_STATE_FAILED: return "FAILED";
        case OTA_STATE_CANCELED: return "CANCELED";
        case OTA_STATE_WAITING_BOOTLOADER: return "WAITING_BOOTLOADER";
        default: return "UNKNOWN";
    }
}

esp_err_t ota_cloud_get_status(ota_status_t *out) {
    if (!out) return ESP_ERR_INVALID_ARG;
    lock_ctx();
    *out = s_status;
    unlock_ctx();
    return ESP_OK;
}

esp_err_t ota_cloud_get_config(ota_config_t *out) {
    if (!out) return ESP_ERR_INVALID_ARG;
    lock_ctx();
    *out = s_cfg;
    unlock_ctx();
    return ESP_OK;
}

esp_err_t ota_cloud_set_config(const ota_config_t *cfg) {
    if (!cfg || cfg->check_interval_sec == 0) return ESP_ERR_INVALID_ARG;

    lock_ctx();
    s_cfg = *cfg;
    s_status.auto_check = cfg->auto_check;
    s_status.auto_flash = cfg->auto_flash;
    s_status.check_interval_sec = cfg->check_interval_sec;
    if (cfg->manifest_url[0] != '\0') {
        safe_copy(s_status.manifest_url, sizeof(s_status.manifest_url), cfg->manifest_url);
    }
    if (s_status.sta_connected && s_cfg.auto_check) {
        s_next_check_at_ms = mg_millis();
    }
    esp_err_t err = save_cfg_locked();
    unlock_ctx();
    return err;
}

void ota_cloud_notify_sta_connected(bool connected) {
    lock_ctx();
    s_status.sta_connected = connected;
    if (connected && s_cfg.auto_check) {
        s_next_check_at_ms = mg_millis();
    }
    unlock_ctx();
}

esp_err_t ota_cloud_mark_staged(const char *filepath) {
    if (!filepath || filepath[0] == '\0') return ESP_ERR_INVALID_ARG;
    if (!file_exists(filepath)) return ESP_ERR_NOT_FOUND;

    lock_ctx();
    if (s_status.busy) {
        unlock_ctx();
        return ESP_ERR_INVALID_STATE;
    }
    safe_copy(s_status.firmware_url, sizeof(s_status.firmware_url), filepath);
    s_status.pending_flash = true;
    s_status.state = OTA_STATE_WAITING_BOOTLOADER;
    s_status.cancel_requested = false;
    clear_error_locked();
    esp_err_t err = save_cfg_locked();
    unlock_ctx();
    return err;
}

bool ota_cloud_recovery_allowed(const char *filepath) {
    bool allowed = false;
    lock_ctx();
    if (filepath && filepath[0] != '\0' && s_status.pending_flash && !s_status.busy && file_exists(filepath)) {
        allowed = true;
    }
    unlock_ctx();
    return allowed;
}

void ota_cloud_on_stm32_result(bool success, const char *filepath, void *ctx) {
    (void) ctx;
    lock_ctx();
    s_status.busy = false;
    s_status.cancel_requested = false;
    if (success) {
        s_status.state = OTA_STATE_SUCCESS;
        s_status.bytes_done = s_status.bytes_total;
        s_status.pending_flash = false;
        s_last_failed_version_code = 0;
        s_last_failed_ms = 0;
        if (s_status.target_version_code > 0) {
            s_status.current_version_code = s_status.target_version_code;
            safe_copy(s_status.current_version_label, sizeof(s_status.current_version_label), s_status.target_version_label);
        }
        clear_error_locked();
        (void) save_cfg_locked();
        if (filepath && filepath[0] != '\0') {
            unlink(filepath);
        }
    } else {
        s_status.state = OTA_STATE_FAILED;
        set_error_locked("STM32 flash failed");
        if (s_status.target_version_code > 0) {
            s_last_failed_version_code = (uint32_t) s_status.target_version_code;
            s_last_failed_ms = mg_millis();
        }
        s_status.pending_flash = file_exists(OTA_FINAL_PATH);
        (void) save_cfg_locked();
    }
    unlock_ctx();
}

esp_err_t ota_cloud_init(void) {
    if (s_initialized) return ESP_OK;

    if (!s_mutex) {
        s_mutex = xSemaphoreCreateMutex();
        if (!s_mutex) return ESP_ERR_NO_MEM;
    }

    lock_ctx();
    esp_err_t err = load_state_locked();
    unlock_ctx();
    if (err != ESP_OK) return err;

    stm32_ota_set_callbacks(ota_cloud_on_stm32_result, ota_cloud_recovery_allowed, NULL);

    if (!s_scheduler_task) {
        BaseType_t ok = xTaskCreate(ota_scheduler_task, "ota_scheduler", 4096, NULL, 4, &s_scheduler_task);
        if (ok != pdPASS) return ESP_FAIL;
    }

    s_initialized = true;
    ESP_LOGI(TAG, "OTA cloud ready: auto_check=%d auto_flash=%d interval=%lu manifest=%s",
             s_cfg.auto_check, s_cfg.auto_flash, (unsigned long) s_cfg.check_interval_sec, s_cfg.manifest_url);
    return ESP_OK;
}

esp_err_t ota_cloud_check_now(const char *manifest_url, bool force) {
    return ota_enqueue_job(OTA_JOB_CHECK, manifest_url, force);
}

esp_err_t ota_cloud_start_now(const char *manifest_url, bool force) {
    return ota_enqueue_job(OTA_JOB_START, manifest_url, force);
}

esp_err_t ota_cloud_flash_staged_now(void) {
    return ota_enqueue_job(OTA_JOB_FLASH, NULL, false);
}

esp_err_t ota_cloud_cancel(void) {
    lock_ctx();
    if (!s_status.busy) {
        s_status.state = OTA_STATE_IDLE;
        unlock_ctx();
        return ESP_OK;
    }
    s_status.cancel_requested = true;
    s_status.state = OTA_STATE_CANCELED;
    set_error_locked("Cancel requested");
    unlock_ctx();
    return ESP_OK;
}




