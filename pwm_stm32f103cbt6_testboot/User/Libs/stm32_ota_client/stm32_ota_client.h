#ifndef STM32_OTA_CLIENT_H
#define STM32_OTA_CLIENT_H

#include "stm32f1xx_hal.h"
#include <stdbool.h>

/**
 * @brief Initialize the OTA Client with the configured UART handle
 * 
 * @param huart Pointer to the UART handle used for OTA (e.g., &huart2)
 */
void STM32_OTA_Client_Init(UART_HandleTypeDef *huart);

/**
 * @brief Poll for OTA start command (0x55) from the ESP32.
 * Call this function periodically in your main loop.
 * It uses non-blocking HAL_UART_Receive with a 10ms timeout.
 */
void STM32_OTA_Client_Poll(void);

#endif /* STM32_OTA_CLIENT_H */
