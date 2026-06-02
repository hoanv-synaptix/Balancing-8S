#include "stm32_ota.h"
#include "ymodem_sender.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <string.h>
#include <stdio.h>
#include <unistd.h>

static const char *TAG = "stm32_ota";

static uart_port_t s_uart_num = UART_NUM_1;
static gpio_num_t s_led_pin = GPIO_NUM_NC;
static bool s_in_progress = false;
static char s_filepath[128];
static stm32_ota_result_cb_t s_result_cb = NULL;
static stm32_ota_recovery_cb_t s_recovery_cb = NULL;
static void *s_cb_ctx = NULL;

static void ota_task(void *param) {
    s_in_progress = true;

    if (s_led_pin != GPIO_NUM_NC) {
        gpio_config_t led_cfg = {
            .pin_bit_mask = (1ULL << s_led_pin),
            .mode = GPIO_MODE_OUTPUT,
            .pull_up_en = GPIO_PULLUP_DISABLE,
            .pull_down_en = GPIO_PULLDOWN_DISABLE,
            .intr_type = GPIO_INTR_DISABLE,
        };
        gpio_config(&led_cfg);
        gpio_set_level(s_led_pin, 0);
    }

    uart_flush_input(s_uart_num);

    ESP_LOGI(TAG, "Sending Software Reset to STM32 and waiting for 'C'...");
    const uint8_t reset_cmd = 0x55;
    uint8_t c;
    bool stm32_in_bootloader = false;
    bool keep_sending_reset = true;

    for (int i = 0; i < 200; i++) {
        if (s_led_pin != GPIO_NUM_NC) {
            gpio_set_level(s_led_pin, i % 2);
        }

        if (keep_sending_reset && (i % 5 == 0)) {
            uart_write_bytes(s_uart_num, &reset_cmd, 1);
            ESP_LOGI(TAG, "Sent 0x55 attempt %d", (i / 5) + 1);
        }

        int len = uart_read_bytes(s_uart_num, &c, 1, pdMS_TO_TICKS(100));
        if (len > 0) {
            ESP_LOGI(TAG, "Wait for C: 0x%02X (%c)", c, c);
            if (c == 'C') {
                stm32_in_bootloader = true;
                break;
            }
            if (c == 'R') {
                keep_sending_reset = false;
                ESP_LOGI(TAG, "STM32 App acknowledged reset command! Stopping 0x55 spam.");
            }
        }
    }

    if (!stm32_in_bootloader) {
        ESP_LOGE(TAG, "STM32 did not enter Bootloader (no 'C' received)");
        s_in_progress = false;
        if (s_result_cb != NULL) {
            s_result_cb(false, s_filepath, s_cb_ctx);
        }
        vTaskDelete(NULL);
        return;
    }

    const char *filename = strrchr(s_filepath, '/');
    if (filename) {
        filename++;
    } else {
        filename = s_filepath;
    }

    ymodem_file_t file = {
        .filepath = s_filepath,
        .filename = filename,
    };

    bool ok = ymodem_send(&file);
    if (ok) {
        ESP_LOGI(TAG, "Deleting %s after success", s_filepath);
        unlink(s_filepath);
    } else {
        ESP_LOGE(TAG, "OTA Failed");
    }

    s_in_progress = false;
    
    if (s_led_pin != GPIO_NUM_NC) {
        gpio_set_level(s_led_pin, 0);
    }

    if (s_result_cb != NULL) {
        s_result_cb(ok, s_filepath, s_cb_ctx);
    }
    vTaskDelete(NULL);
}

static bool file_exists(const char *path) {
    FILE *f = fopen(path, "r");
    if (f) {
        fclose(f);
        return true;
    }
    return false;
}

static void recovery_task(void *param) {
    (void) param;

    uint8_t c;
    bool stm32_in_bootloader = false;
    for (int i = 0; i < 30; i++) {
        int len = uart_read_bytes(s_uart_num, &c, 1, pdMS_TO_TICKS(100));
        if (len > 0 && c == 'C') {
            stm32_in_bootloader = true;
            break;
        }
    }

    if (stm32_in_bootloader) {
        if (file_exists(s_filepath) && (s_recovery_cb == NULL || s_recovery_cb(s_filepath))) {
            ESP_LOGI(TAG, "STM32 is in Bootloader and update file exists! Auto-recovering...");
            xTaskCreate(ota_task, "stm32_ota_task", 4096, NULL, 5, NULL);
        } else {
            ESP_LOGI(TAG, "STM32 is in Bootloader but no recoverable update file found.");
        }
    }

    vTaskDelete(NULL);
}

void stm32_ota_set_callbacks(stm32_ota_result_cb_t result_cb, stm32_ota_recovery_cb_t recovery_cb, void *ctx) {
    s_result_cb = result_cb;
    s_recovery_cb = recovery_cb;
    s_cb_ctx = ctx;
}

void stm32_ota_init(uart_port_t uart_num, gpio_num_t tx_pin, gpio_num_t rx_pin, gpio_num_t led_pin) {
    s_uart_num = uart_num;
    s_led_pin = led_pin;

    strncpy(s_filepath, "/spiffs/update.bin", sizeof(s_filepath) - 1);
    s_filepath[sizeof(s_filepath) - 1] = '\0';

    (void) tx_pin;
    (void) rx_pin;
    ymodem_set_uart(s_uart_num);

    xTaskCreate(recovery_task, "stm32_ota_recovery", 4096, NULL, 5, NULL);
}

bool stm32_ota_is_in_progress(void) {
    return s_in_progress;
}

bool stm32_ota_start_update(const char *filepath) {
    if (s_in_progress || filepath == NULL || filepath[0] == '\0') {
        return false;
    }

    strncpy(s_filepath, filepath, sizeof(s_filepath) - 1);
    s_filepath[sizeof(s_filepath) - 1] = '\0';

    if (xTaskCreate(ota_task, "stm32_ota_task", 4096, NULL, 5, NULL) != pdPASS) {
        return false;
    }
    return true;
}
