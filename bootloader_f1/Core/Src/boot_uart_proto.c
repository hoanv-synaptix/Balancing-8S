#include "boot_uart_proto.h"

static uint16_t rd16(const uint8_t *p) {
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8u);
}

static uint32_t rd32(const uint8_t *p) {
    return (uint32_t)p[0] |
           ((uint32_t)p[1] << 8u) |
           ((uint32_t)p[2] << 16u) |
           ((uint32_t)p[3] << 24u);
}

static void wr16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8u) & 0xFFu);
}

static void wr32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8u) & 0xFFu);
    p[2] = (uint8_t)((v >> 16u) & 0xFFu);
    p[3] = (uint8_t)((v >> 24u) & 0xFFu);
}

static bool type_is_valid(uint8_t type) {
    return type >= BMS_UART_HELLO && type <= BMS_UART_REBOOT_APP;
}

uint16_t boot_uart_header_crc16(const uint8_t raw[BMS_UART_HEADER_SIZE]) {
    uint16_t crc = BMS_UART_HEADER_CRC_INIT;

    for (uint32_t i = 0u; i < BMS_UART_HEADER_SIZE; ++i) {
        uint8_t byte = raw[i];
        if (i == 16u || i == 17u) {
            byte = 0u;
        }

        crc ^= (uint16_t)byte << 8u;
        for (uint32_t bit = 0u; bit < 8u; ++bit) {
            if ((crc & 0x8000u) != 0u) {
                crc = (uint16_t)((crc << 1u) ^ 0x1021u);
            } else {
                crc = (uint16_t)(crc << 1u);
            }
        }
    }

    return crc;
}

bool boot_uart_header_decode(const uint8_t raw[BMS_UART_HEADER_SIZE], bms_uart_header_t *out) {
    if (raw == 0 || out == 0) {
        return false;
    }

    out->magic = rd16(&raw[0]);
    out->proto = raw[2];
    out->type = raw[3];
    out->flags = rd16(&raw[4]);
    out->seq = rd32(&raw[6]);
    out->offset = rd32(&raw[10]);
    out->length = rd16(&raw[14]);
    out->header_crc16 = rd16(&raw[16]);

    return out->magic == BMS_UART_MAGIC &&
           out->proto == BMS_UART_PROTO_VERSION &&
           type_is_valid(out->type) &&
           raw[18] == 0u &&
           raw[19] == 0u &&
           boot_uart_header_crc16(raw) == out->header_crc16 &&
           out->length <= BMS_UART_MAX_PAYLOAD;
}

void boot_uart_header_encode(const bms_uart_header_t *header, uint8_t raw[BMS_UART_HEADER_SIZE]) {
    if (header == 0 || raw == 0) {
        return;
    }

    wr16(&raw[0], header->magic);
    raw[2] = header->proto;
    raw[3] = header->type;
    wr16(&raw[4], header->flags);
    wr32(&raw[6], header->seq);
    wr32(&raw[10], header->offset);
    wr16(&raw[14], header->length);
    wr16(&raw[16], 0u);
    raw[18] = 0u;
    raw[19] = 0u;
    wr16(&raw[16], boot_uart_header_crc16(raw));
}
