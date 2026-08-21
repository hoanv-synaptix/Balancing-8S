#ifndef BMS_SERIAL_LINK_H
#define BMS_SERIAL_LINK_H

#include "stm32f1xx_hal.h"
#include <stdint.h>
#include <stdbool.h>

void BMS_Serial_Link_Init(UART_HandleTypeDef *huart);
void BMS_Serial_Link_Poll(void);

#endif /* BMS_SERIAL_LINK_H */
