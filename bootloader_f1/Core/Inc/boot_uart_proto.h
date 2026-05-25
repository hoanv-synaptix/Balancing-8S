#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define BMS_UART_MAGIC 0x4F42u
#define BMS_UART_PROTO_VERSION 1u
#define BMS_UART_MAX_PAYLOAD 512u
#define BMS_UART_HEADER_SIZE 20u
#define BMS_UART_HEADER_CRC_INIT 0xFFFFu

typedef enum {
    BMS_UART_HELLO = 1u,
    BMS_UART_BEGIN = 2u,
    BMS_UART_DATA = 3u,
    BMS_UART_ACK = 4u,
    BMS_UART_STATUS = 5u,
    BMS_UART_COMMIT = 6u,
    BMS_UART_ABORT = 7u,
    BMS_UART_REBOOT_APP = 8u
} bms_uart_type_t;

typedef struct {
    uint16_t magic;
    uint8_t proto;
    uint8_t type;
    uint16_t flags;
    uint32_t seq;
    uint32_t offset;
    uint16_t length;
    uint16_t header_crc16;
} bms_uart_header_t;

bool boot_uart_header_decode(const uint8_t raw[BMS_UART_HEADER_SIZE], bms_uart_header_t *out);
void boot_uart_header_encode(const bms_uart_header_t *header, uint8_t raw[BMS_UART_HEADER_SIZE]);
uint16_t boot_uart_header_crc16(const uint8_t raw[BMS_UART_HEADER_SIZE]);
