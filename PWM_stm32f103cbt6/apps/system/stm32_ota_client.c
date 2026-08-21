#include "stm32_ota_client.h"
#include "usart.h"
#include "blc_control.h"
#include <string.h>

static UART_HandleTypeDef *s_ota_huart = NULL;
static int s_ota_state = 0;

void STM32_OTA_Client_Init(UART_HandleTypeDef *huart) {
    s_ota_huart = huart;
    s_ota_state = 0;
}

void STM32_OTA_Client_Poll(void) {
    if (s_ota_huart == NULL) return;

    if (s_ota_state == 0) {
        if (usart1_rx_available() > 0) {
            uint8_t rx_buf;
            if (usart1_rx(&rx_buf, 1) == 1) {
                if (rx_buf == 0x55) {
                    // Acknowledge ESP32 immediately
                    const char ack[] = "RST\r\n";
                    HAL_UART_Transmit(s_ota_huart, (uint8_t*)ack, sizeof(ack)-1, 50);

                    // Gracefully stop hardware and suspend all auto logic
                    BLC_Control_Suspend();
                    s_ota_state = 1;
                }
            }
        }
    } else if (s_ota_state == 1) {
        // Wait until balancing and measurements are completely stopped
        const BLC_Control_t *state = BLC_Control_GetState();
        if (state->state == BLC_CONTROL_MEAS_IDLE && !state->balance_active) {
            // Safe to reset now
            HAL_Delay(50);
            __HAL_RCC_PWR_CLK_ENABLE();
            __HAL_RCC_BKP_CLK_ENABLE();
            HAL_PWR_EnableBkUpAccess();
            BKP->DR1 = 0x55AA;
            NVIC_SystemReset();
        }
    }
}
