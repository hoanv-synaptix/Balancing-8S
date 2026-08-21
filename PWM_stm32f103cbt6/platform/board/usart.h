#ifndef USART_H
#define USART_H

#include <stdint.h>
#include <stdbool.h>
#include "stm32f1xx_hal.h"

extern UART_HandleTypeDef huart1;
extern UART_HandleTypeDef huart2;
extern UART_HandleTypeDef huart3;

void usart1_init(void);
void usart2_init(void);
void usart3_init(void);

uint16_t usart1_tx(const uint8_t *data, uint16_t len);
uint16_t usart2_tx(const uint8_t *data, uint16_t len);
uint16_t usart3_tx(const uint8_t *data, uint16_t len);

uint16_t usart1_rx(uint8_t *data, uint16_t max_len);
uint16_t usart2_rx(uint8_t *data, uint16_t max_len);
uint16_t usart3_rx(uint8_t *data, uint16_t max_len);

uint16_t usart1_rx_available(void);
uint16_t usart2_rx_available(void);
uint16_t usart3_rx_available(void);

bool usart1_peek(uint8_t *byte);
bool usart2_peek(uint8_t *byte);
bool usart3_peek(uint8_t *byte);

void usart1_flush(void);
void usart2_flush(void);
void usart3_flush(void);

/* Call from the real USART IRQ handler to feed the RX ring. */
void usart1_irq_handler(void);
void usart2_irq_handler(void);
void usart3_irq_handler(void);

void esp32_wake_init(void);
void esp32_wake_set(bool enable);

#endif // USART_H
