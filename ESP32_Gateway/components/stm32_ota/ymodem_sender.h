#pragma once

#include <stdint.h>
#include <stdbool.h>

typedef struct {
    const char *filepath;
    const char *filename;
} ymodem_file_t;

/**
 * @brief Initialize YMODEM
 */
void ymodem_init(void);

/**
 * @brief Set the UART port for YMODEM
 */
void ymodem_set_uart(int uart_num);

/**
 * @brief Send a file using YMODEM
 * 
 * @param file The file details to send
 * @return true if successful, false otherwise
 */
bool ymodem_send(ymodem_file_t *file);
