#include "app_main.h"
#include "main.h"
#include "phase_pwm_control.h"
#include "dwin.h"
#include "stm32_ota_client.h"
#include <string.h>
#include <stdio.h>

extern TIM_HandleTypeDef htim1;
extern UART_HandleTypeDef huart2;

/* -----------------------------------------------------------------------
 * Init: Start PWM only. NO interrupt-based UART (avoids VTOR issues).
 * OTA trigger is handled by polling in app_main_loop instead.
 * ----------------------------------------------------------------------- */
void app_main_init(void) {
    uint32_t test_freq = 100000; // 100kHz
    uint8_t  test_duty = 40;
    phase_pwm_start(&htim1, test_freq, test_duty, 100, NULL);
    
    // Initialize OTA Client
    STM32_OTA_Client_Init(&huart2);
}

/* -----------------------------------------------------------------------
 * Main Loop: Poll UART2 for OTA trigger byte 0x55.
 * Using HAL_UART_Receive (polling) instead of interrupt to avoid
 * any VTOR/vector table relocation issues.
 * ----------------------------------------------------------------------- */
void app_main_loop(void) {
    // Poll OTA Client (non-blocking)
    STM32_OTA_Client_Poll();

    // Toggle LED
    HAL_GPIO_TogglePin(LED_STATUS_GPIO_Port, LED_STATUS_Pin);
    HAL_Delay(2000); // ~100ms per loop (10ms used in HAL_UART_Receive inside poll)
}

