#ifndef STM32_OTA_CLIENT_H
#define STM32_OTA_CLIENT_H
#include "main.h"
void STM32_OTA_Client_Init(UART_HandleTypeDef *huart);
void STM32_OTA_Client_Poll(void);
#endif
