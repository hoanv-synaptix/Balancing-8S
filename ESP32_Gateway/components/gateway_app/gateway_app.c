#include "gateway_app.h"

#include "driver/gpio.h"
#include "driver/uart.h"
#include "esp_err.h"

#include "gateway_storage.h"
#include "gateway_web.h"
#include "gateway_wifi.h"
#include "ota_cloud.h"
#include "stm32_ota.h"
#include "gateway_mqtt.h"
#include "bms_serial_master.h"

#define TXD_PIN GPIO_NUM_4
#define RXD_PIN GPIO_NUM_5
#define UART_PORT UART_NUM_1
#define LED_DEBUG_PIN GPIO_NUM_8  // Built-in LED on ESP32-C3 DevKit

static esp_err_t init_uart(void) {
  const uart_config_t uart_config = {
      .baud_rate = 115200,
      .data_bits = UART_DATA_8_BITS,
      .parity = UART_PARITY_DISABLE,
      .stop_bits = UART_STOP_BITS_1,
      .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
      .source_clk = UART_SCLK_DEFAULT,
  };

  esp_err_t err = uart_param_config(UART_PORT, &uart_config);
  if (err != ESP_OK) {
    return err;
  }
  err = uart_set_pin(UART_PORT, TXD_PIN, RXD_PIN, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
  if (err != ESP_OK) {
    return err;
  }

  // Enable internal pull-up on RX pin to prevent floating noise acting as an antenna
  gpio_set_pull_mode(RXD_PIN, GPIO_PULLUP_ONLY);

  return uart_driver_install(UART_PORT, 4096, 1024, 0, NULL, 0);
}

static void led_indicator_task(void *arg) {
    gpio_config_t led_cfg = {
        .pin_bit_mask = (1ULL << LED_DEBUG_PIN),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&led_cfg);
    
    ota_status_t status;
    int led_state = 0;
    while(1) {
        if (ota_cloud_get_status(&status) == ESP_OK) {
            if (status.busy) {
                // Blink when busy (checking, downloading, flashing)
                led_state = !led_state;
                gpio_set_level(LED_DEBUG_PIN, led_state);
                vTaskDelay(pdMS_TO_TICKS(100)); // fast blink
            } else if (status.state == OTA_STATE_SUCCESS) {
                // Solid ON for success
                gpio_set_level(LED_DEBUG_PIN, 1);
                vTaskDelay(pdMS_TO_TICKS(500));
            } else {
                // OFF when idle or failed
                gpio_set_level(LED_DEBUG_PIN, 0);
                vTaskDelay(pdMS_TO_TICKS(500));
            }
        } else {
            vTaskDelay(pdMS_TO_TICKS(500));
        }
    }
}

esp_err_t gateway_app_init(void) {
  gateway_wifi_settings_t wifi_settings = {0};

  ESP_ERROR_CHECK(gateway_storage_init());
  ESP_ERROR_CHECK(gateway_storage_load_wifi_settings(&wifi_settings));
  ESP_ERROR_CHECK(init_uart());
  bms_master_init(UART_PORT);
  ESP_ERROR_CHECK(gateway_wifi_init(&wifi_settings));

  ESP_ERROR_CHECK(ota_cloud_init());
  
  // Pass GPIO_NUM_NC to stm32_ota so it doesn't control the LED
  stm32_ota_init(UART_PORT, TXD_PIN, RXD_PIN, GPIO_NUM_NC);

  // Start the global LED indicator task
  xTaskCreate(led_indicator_task, "led_task", 2048, NULL, 5, NULL);

  // Initialize MQTT to listen for remote OTA triggers
  ESP_ERROR_CHECK(gateway_mqtt_init());

  ESP_ERROR_CHECK(gateway_web_init());
  return ESP_OK;
}

