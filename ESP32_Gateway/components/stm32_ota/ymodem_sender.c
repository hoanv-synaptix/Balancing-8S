#include "ymodem_sender.h"
#include "driver/uart.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <string.h>
#include <stdio.h>

static int s_uart_port = 1; // Default to UART_NUM_1 (1)

void ymodem_set_uart(int uart_num) {
    s_uart_port = uart_num;
}

#define SOH 0x01
#define STX 0x02
#define EOT 0x04
#define ACK 0x06
#define NAK 0x15
#define CAN 0x18
#define C_CHAR 'C'

#define PACKET_SEQNO_INDEX 1
#define PACKET_SEQNO_COMP_INDEX 2
#define PACKET_HEADER 3
#define PACKET_TRAILER 2
#define PACKET_OVERHEAD (PACKET_HEADER + PACKET_TRAILER)
#define PACKET_SIZE 128
#define PACKET_1K_SIZE 1024

#define YMODEM_TIMEOUT_MS 5000
#define MAX_ERRORS 5

static const char *TAG = "ymodem_sender";

static uint16_t UpdateCRC16(uint16_t crcIn, uint8_t byte) {
    uint32_t crc = crcIn;
    uint32_t in = byte | 0x100;

    do {
        crc <<= 1;
        in <<= 1;
        if (in & 0x100) ++crc;
        if (crc & 0x10000) crc ^= 0x1021;
    } while (!(in & 0x10000));

    return crc & 0xffffu;
}

static uint16_t Cal_CRC16(const uint8_t *data, uint32_t size) {
    uint32_t crc = 0;
    const uint8_t *dataEnd = data + size;

    while (data < dataEnd) crc = UpdateCRC16(crc, *data++);

    crc = UpdateCRC16(crc, 0);
    crc = UpdateCRC16(crc, 0);

    return crc & 0xffffu;
}

static void ymodem_uart_flush(void) {
    uart_flush_input(s_uart_port);
}

static int receive_byte(uint8_t *c, uint32_t timeout_ms) {
    int length = uart_read_bytes(s_uart_port, c, 1, timeout_ms / portTICK_PERIOD_MS);
    return length > 0 ? 0 : -1;
}

static void send_byte(uint8_t c) {
    uart_write_bytes(s_uart_port, (const char *)&c, 1);
}

static bool wait_for_char(uint8_t expected, uint32_t timeout_ms) {
    uint8_t c;
    TickType_t start_tick = xTaskGetTickCount();
    uint32_t elapsed_ms = 0;
    
    while (elapsed_ms < timeout_ms) {
        int length = uart_read_bytes(s_uart_port, &c, 1, pdMS_TO_TICKS(100));
        if (length > 0) {
            ESP_LOGI(TAG, "wait_for_char received: 0x%02X (%c)", c, c);
            if (c == expected) {
                return true;
            }
        }
        elapsed_ms = (xTaskGetTickCount() - start_tick) * portTICK_PERIOD_MS;
    }
    return false;
}

static bool send_packet(uint8_t *data, int length, uint8_t seqno) {
    uint8_t packet[PACKET_1K_SIZE + PACKET_OVERHEAD];
    uint16_t packet_size = (length <= PACKET_SIZE) ? PACKET_SIZE : PACKET_1K_SIZE;

    packet[0] = (packet_size == PACKET_SIZE) ? SOH : STX;
    packet[1] = seqno;
    packet[2] = ~seqno;

    memset(&packet[3], 0x1A, packet_size);
    memcpy(&packet[3], data, length);

    uint16_t crc = Cal_CRC16(&packet[3], packet_size);
    packet[3 + packet_size] = crc >> 8;
    packet[3 + packet_size + 1] = crc & 0xFF;

    for (int err = 0; err < MAX_ERRORS; err++) {
        uart_write_bytes(s_uart_port, (const char *)packet, packet_size + PACKET_OVERHEAD);

        uint8_t c;
        if (receive_byte(&c, YMODEM_TIMEOUT_MS) == 0) {
            if (c == ACK) return true;
            if (c == CAN) return false;
        }
    }
    return false;
}

void ymodem_init(void) {
    // UART init is already done in main.c
}

bool ymodem_send(ymodem_file_t *file) {
    FILE *f = fopen(file->filepath, "rb");
    if (!f) {
        ESP_LOGE(TAG, "Failed to open file: %s", file->filepath);
        return false;
    }

    fseek(f, 0, SEEK_END);
    uint32_t file_length = ftell(f);
    fseek(f, 0, SEEK_SET);

    ESP_LOGI(TAG, "Starting YMODEM transfer for %s (%lu bytes)", file->filename, file_length);
    ymodem_uart_flush();

    // 1. Wait for 'C' from receiver
    bool connected = false;
    for (int i = 0; i < 5; i++) { // Wait up to 10 seconds total (5 * 2s)
        if (wait_for_char(C_CHAR, YMODEM_TIMEOUT_MS)) {
            connected = true;
            break;
        }
    }

    if (!connected) {
        ESP_LOGE(TAG, "Timeout waiting for receiver 'C'");
        fclose(f);
        return false;
    }

    // 2. Send Block 0 (Filename and Size)
    uint8_t block0[PACKET_SIZE];
    memset(block0, 0, PACKET_SIZE);
    int name_len = snprintf((char *)block0, PACKET_SIZE, "%s", file->filename);
    snprintf((char *)block0 + name_len + 1, PACKET_SIZE - name_len - 1, "%lu", file_length);

    if (!send_packet(block0, PACKET_SIZE, 0)) {
        ESP_LOGE(TAG, "Failed to send Block 0");
        fclose(f);
        return false;
    }

    // Receiver should send ACK then 'C' again
    if (!wait_for_char(C_CHAR, YMODEM_TIMEOUT_MS)) {
        ESP_LOGE(TAG, "Timeout waiting for 'C' after Block 0");
        fclose(f);
        return false;
    }

    // 3. Send data blocks
    uint32_t offset = 0;
    uint8_t seqno = 1;
    uint8_t data_buf[PACKET_1K_SIZE];

    while (offset < file_length) {
        uint32_t remaining = file_length - offset;
        uint32_t send_len = (remaining > PACKET_1K_SIZE) ? PACKET_1K_SIZE : remaining;

        memset(data_buf, 0x1A, PACKET_1K_SIZE); // Padding with 0x1A (EOF)
        size_t read_len = fread(data_buf, 1, send_len, f);
        if (read_len != send_len) {
            ESP_LOGE(TAG, "Failed to read file at offset %lu", offset);
            fclose(f);
            return false;
        }

        if (!send_packet(data_buf, send_len, seqno)) {
            ESP_LOGE(TAG, "Failed to send data block %u", seqno);
            fclose(f);
            return false;
        }

        offset += send_len;
        seqno++;
    }

    fclose(f);

    // 4. Send EOT
    bool eot_acked = false;
    for (int err = 0; err < MAX_ERRORS; err++) {
        send_byte(EOT);
        uint8_t c;
        if (receive_byte(&c, YMODEM_TIMEOUT_MS) == 0) {
            if (c == ACK) {
                eot_acked = true;
                break;
            } else if (c == NAK) {
                continue;
            }
        }
    }

    if (!eot_acked) {
        ESP_LOGE(TAG, "Failed to receive ACK for EOT");
        return false;
    }

    // Note: Some standard YMODEM receivers expect an empty Block 0 to formally close the session.
    // However, this STM32 bootloader jumps to the app immediately after acknowledging EOT.
    // Waiting for 'C' and sending an empty Block 0 here causes a 30-second timeout.
    // So we skip the final Block 0.

    ESP_LOGI(TAG, "YMODEM transfer completed successfully");
    return true;
}

