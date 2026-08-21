#include "usart.h"
#include "main.h"
#include <string.h>

#define RX_BUF_SIZE  256

typedef struct {
    volatile uint8_t rx_buf[RX_BUF_SIZE];
    volatile uint16_t rx_head;
    volatile uint16_t rx_tail;
} uart_ring_t;

static uart_ring_t uart1_ring = {0};
static uart_ring_t uart2_ring = {0};
static uart_ring_t uart3_ring = {0};

/* Extern UART handles — declared in main.c */
extern UART_HandleTypeDef huart1;
extern UART_HandleTypeDef huart2;
extern UART_HandleTypeDef huart3;

void usart1_init(void) {
    /* ESP32 wake pin: PA12 (BLE_nWK shared) as push-pull output, HIGH = wake */
    GPIO_InitTypeDef gpio = {0};
    gpio.Mode = GPIO_MODE_OUTPUT_PP;
    gpio.Speed = GPIO_SPEED_FREQ_LOW;
    gpio.Pin = BLE_nWK_Pin;
    HAL_GPIO_Init(BLE_nWK_GPIO_Port, &gpio);
    HAL_GPIO_WritePin(BLE_nWK_GPIO_Port, BLE_nWK_Pin, GPIO_PIN_SET);
    
    __HAL_UART_ENABLE_IT(&huart1, UART_IT_RXNE);
}
void usart2_init(void) {
    /* DWIN uses the USART2 RXNE path.  The ring is drained by the main loop;
     * the IRQ only copies bytes and clears the peripheral condition. */
    __HAL_UART_ENABLE_IT(&huart2, UART_IT_RXNE);
}
void usart3_init(void) {
    /* USART3 is initialized by CubeMX in main.c. Enable RXNE interrupt here
     * so the application-owned IRQ handler can feed the ring buffer. */
    __HAL_UART_ENABLE_IT(&huart3, UART_IT_RXNE);
}

void esp32_wake_init(void) {
    GPIO_InitTypeDef gpio = {0};
    gpio.Mode = GPIO_MODE_OUTPUT_PP;
    gpio.Speed = GPIO_SPEED_FREQ_LOW;
    gpio.Pin = BLE_nWK_Pin;
    HAL_GPIO_Init(BLE_nWK_GPIO_Port, &gpio);
    HAL_GPIO_WritePin(BLE_nWK_GPIO_Port, BLE_nWK_Pin, GPIO_PIN_SET);
}

void esp32_wake_set(bool enable) {
    HAL_GPIO_WritePin(BLE_nWK_GPIO_Port, BLE_nWK_Pin,
        enable ? GPIO_PIN_SET : GPIO_PIN_RESET);
}

static void uart_rx_push(uart_ring_t *r, uint8_t byte) {
    uint16_t next = (r->rx_head + 1) % RX_BUF_SIZE;
    if (next != r->rx_tail) {
        r->rx_buf[r->rx_head] = byte;
        r->rx_head = next;
    }
}

static uint16_t uart_rx_pull(uart_ring_t *r, uint8_t *data, uint16_t max_len) {
    uint16_t count = 0;
    while (r->rx_tail != r->rx_head && count < max_len) {
        data[count++] = r->rx_buf[r->rx_tail];
        r->rx_tail = (r->rx_tail + 1) % RX_BUF_SIZE;
    }
    return count;
}

static uint16_t uart_rx_available(uart_ring_t *r) {
    if (r->rx_head >= r->rx_tail)
        return r->rx_head - r->rx_tail;
    return RX_BUF_SIZE - r->rx_tail + r->rx_head;
}

static bool uart_rx_peek(uart_ring_t *r, uint8_t *byte) {
    if (r->rx_tail == r->rx_head) return false;
    *byte = r->rx_buf[r->rx_tail];
    return true;
}

uint16_t usart1_tx(const uint8_t *data, uint16_t len) {
    HAL_UART_Transmit(&huart1, (uint8_t *)data, len, 100);
    return len;
}

uint16_t usart2_tx(const uint8_t *data, uint16_t len) {
    HAL_StatusTypeDef status;
    HAL_GPIO_WritePin(RS485_DIR_GPIO_Port, RS485_DIR_Pin, GPIO_PIN_SET);
    status = HAL_UART_Transmit(&huart2, (uint8_t *)data, len, 100);
    if (status == HAL_OK) {
        const uint32_t started = HAL_GetTick();
        while (__HAL_UART_GET_FLAG(&huart2, UART_FLAG_TC) == RESET &&
               (uint32_t)(HAL_GetTick() - started) <= 100U) {
        }
        if (__HAL_UART_GET_FLAG(&huart2, UART_FLAG_TC) == RESET) status = HAL_TIMEOUT;
    }
    HAL_GPIO_WritePin(RS485_DIR_GPIO_Port, RS485_DIR_Pin, GPIO_PIN_RESET);
    return status == HAL_OK ? len : 0U;
}

uint16_t usart3_tx(const uint8_t *data, uint16_t len) {
    HAL_UART_Transmit(&huart3, (uint8_t *)data, len, 100);
    return len;
}

uint16_t usart1_rx(uint8_t *data, uint16_t max_len) { return uart_rx_pull(&uart1_ring, data, max_len); }
uint16_t usart2_rx(uint8_t *data, uint16_t max_len) { return uart_rx_pull(&uart2_ring, data, max_len); }
uint16_t usart3_rx(uint8_t *data, uint16_t max_len) { return uart_rx_pull(&uart3_ring, data, max_len); }

uint16_t usart1_rx_available(void) { return uart_rx_available(&uart1_ring); }
uint16_t usart2_rx_available(void) { return uart_rx_available(&uart2_ring); }
uint16_t usart3_rx_available(void) { return uart_rx_available(&uart3_ring); }

bool usart1_peek(uint8_t *byte) { return uart_rx_peek(&uart1_ring, byte); }
bool usart2_peek(uint8_t *byte) { return uart_rx_peek(&uart2_ring, byte); }
bool usart3_peek(uint8_t *byte) { return uart_rx_peek(&uart3_ring, byte); }

void usart1_flush(void) { uart1_ring.rx_head = uart1_ring.rx_tail = 0; }
void usart2_flush(void) { uart2_ring.rx_head = uart2_ring.rx_tail = 0; }
void usart3_flush(void) { uart3_ring.rx_head = uart3_ring.rx_tail = 0; }

void usart3_irq_handler(void)
{
    if (__HAL_UART_GET_FLAG(&huart3, UART_FLAG_RXNE)) {
        uart_rx_push(&uart3_ring, (uint8_t)(huart3.Instance->DR & 0xFFu));
    }
    if (__HAL_UART_GET_FLAG(&huart3, UART_FLAG_ORE)) {
        __HAL_UART_CLEAR_OREFLAG(&huart3);
    }
}

/* UART ISR handlers — implemented here (usart.c) so they can access the
 * static ring buffers. Defined as weak so they can be overridden.
 * The actual handlers in stm32f1xx_it.c are the ones that fire;
 * these weak versions provide ring-buffer RX when used from there. */
void usart1_irq_handler(void) {
    if (__HAL_UART_GET_FLAG(&huart1, UART_FLAG_RXNE)) {
        uint8_t data = (uint8_t)(huart1.Instance->DR & 0xFF);
        uart_rx_push(&uart1_ring, data);
    }
}

void usart2_irq_handler(void) {
    if (__HAL_UART_GET_FLAG(&huart2, UART_FLAG_RXNE)) {
        uint8_t data = (uint8_t)(huart2.Instance->DR & 0xFF);
        uart_rx_push(&uart2_ring, data);
    }
    if (__HAL_UART_GET_FLAG(&huart2, UART_FLAG_ORE)) {
        __HAL_UART_CLEAR_OREFLAG(&huart2);
    }
}

void __attribute__((weak)) USART3_IRQHandler(void) {
    if (__HAL_UART_GET_FLAG(&huart3, UART_FLAG_RXNE)) {
        uint8_t data = (uint8_t)(huart3.Instance->DR & 0xFF);
        uart_rx_push(&uart3_ring, data);
    }
}
