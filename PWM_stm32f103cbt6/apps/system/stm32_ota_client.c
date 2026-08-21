#include "stm32_ota_client.h"
#include "usart.h"
#include <string.h>

static UART_HandleTypeDef *s_ota_huart = NULL;

void STM32_OTA_Client_Init(UART_HandleTypeDef *huart) {
    s_ota_huart = huart;
}

void STM32_OTA_Client_Poll(void) {
    if (s_ota_huart == NULL) return;
    if (usart1_rx_available() > 0) {
        uint8_t rx_buf;
        if (usart1_rx(&rx_buf, 1) == 1) {
            if (rx_buf == 0x55) {
                const char ack[] = "RST\r\n";
                HAL_UART_Transmit(s_ota_huart, (uint8_t*)ack, sizeof(ack)-1, 50);
                HAL_Delay(50);
                __HAL_RCC_PWR_CLK_ENABLE();
                __HAL_RCC_BKP_CLK_ENABLE();
                HAL_PWR_EnableBkUpAccess();
                BKP->DR1 = 0x55AA;
                NVIC_SystemReset();
            }
        }
    }
}
