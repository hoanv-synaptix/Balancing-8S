#pragma once

#include <stdbool.h>
#include "driver/uart.h"
#include "driver/gpio.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*stm32_ota_result_cb_t)(bool success, const char *filepath, void *ctx);
typedef bool (*stm32_ota_recovery_cb_t)(const char *filepath);

/**
 * @brief Initialize the STM32 OTA module
 *
 * @param uart_num The UART port used for communication (e.g. UART_NUM_1)
 * @param tx_pin The TX pin
 * @param rx_pin The RX pin
 * @param led_pin An optional LED pin to blink during the OTA sequence. Pass GPIO_NUM_NC if unused.
 */
void stm32_ota_init(uart_port_t uart_num, gpio_num_t tx_pin, gpio_num_t rx_pin, gpio_num_t led_pin);

/**
 * @brief Register callbacks for OTA completion and bootloader recovery gating.
 */
void stm32_ota_set_callbacks(stm32_ota_result_cb_t result_cb, stm32_ota_recovery_cb_t recovery_cb, void *ctx);

/**
 * @brief Check if an OTA update is currently in progress
 *
 * @return true if an update is running
 */
bool stm32_ota_is_in_progress(void);

/**
 * @brief Start the OTA update using the specified firmware file
 *
 * @param filepath The absolute path to the firmware file (e.g. "/spiffs/update.bin")
 * @return true if the OTA task was successfully created
 */
bool stm32_ota_start_update(const char *filepath);

#ifdef __cplusplus
}
#endif
