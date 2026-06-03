#include "stm32_ota_client.h"

static UART_HandleTypeDef *s_ota_huart = NULL;
static uint8_t s_rx_buf = 0;
static volatile bool s_ota_requested = false;

void STM32_OTA_Client_Init(UART_HandleTypeDef *huart) {
    s_ota_huart = huart;
    
    // Start listening for 0x55 in background (interrupt mode)
    if (s_ota_huart != NULL) {
        HAL_UART_Receive_IT(s_ota_huart, &s_rx_buf, 1);
    }
}

void STM32_OTA_Client_Poll(void) {
    if (s_ota_requested && s_ota_huart != NULL) {
        s_ota_requested = false;
        
        // Send ACK back to ESP32
        const char ack[] = "RST\r\n";
        HAL_UART_Transmit(s_ota_huart, (uint8_t*)ack, sizeof(ack)-1, 50);
        
        // Give ESP32 a short moment to process the ACK
        HAL_Delay(50); 
        
        // Enable PWR and BKP clocks
        __HAL_RCC_PWR_CLK_ENABLE();
        __HAL_RCC_BKP_CLK_ENABLE();
        
        // Enable write access to Backup domain
        HAL_PWR_EnableBkUpAccess();
        
        // Write magic word 0x55AA to BKP_DR1
        BKP->DR1 = 0x55AA;
        
        // Trigger Software Reset into Bootloader
        NVIC_SystemReset();
    }
}

void HAL_UART_RxCpltCallback(UART_HandleTypeDef *huart) {
    if (huart == s_ota_huart) {
        if (s_rx_buf == 0x55) {
            // Set flag to handle reset in main loop to avoid HAL_Delay in ISR
            s_ota_requested = true;
        } else {
            // Keep listening if it was not 0x55
            HAL_UART_Receive_IT(s_ota_huart, &s_rx_buf, 1);
        }
    }
}


