#include "bms_serial_master.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <string.h>

static const char *TAG = "bms_master";
static uart_port_t s_uart_num = UART_NUM_1;

#define CMD_GET_VOLTAGES 0x10
#define CMD_GET_TEMPS    0x11
#define CMD_GET_IR       0x12
#define CMD_GET_STATUS   0x13
#define CMD_GET_CONFIG   0x14
#define CMD_SET_CONFIG   0x20

void bms_master_init(uart_port_t uart_num) {
    s_uart_num = uart_num;
}

static esp_err_t send_and_receive(uint8_t cmd, const uint8_t *tx_payload, uint8_t tx_len, uint8_t *rx_payload, uint8_t expected_rx_len) {
    uart_flush_input(s_uart_num);

    uint8_t tx_buf[64];
    int tx_idx = 0;
    tx_buf[tx_idx++] = 0xAA;
    tx_buf[tx_idx++] = 0xBB;
    tx_buf[tx_idx++] = tx_len;
    tx_buf[tx_idx++] = cmd;
    uint8_t tx_chk = tx_len ^ cmd;
    
    if (tx_len > 0 && tx_payload != NULL) {
        memcpy(&tx_buf[tx_idx], tx_payload, tx_len);
        for (int i = 0; i < tx_len; i++) {
            tx_chk ^= tx_payload[i];
        }
        tx_idx += tx_len;
    }
    tx_buf[tx_idx++] = tx_chk;

    uart_write_bytes(s_uart_num, tx_buf, tx_idx);

    // Wait for response
    uint8_t rx_state = 0;
    uint8_t rx_len = 0;
    uint8_t rx_cmd = 0;
    uint8_t rx_chk = 0;
    int rx_idx = 0;

    TickType_t start = xTaskGetTickCount();
    while (xTaskGetTickCount() - start < pdMS_TO_TICKS(500)) {
        uint8_t b;
        int len = uart_read_bytes(s_uart_num, &b, 1, pdMS_TO_TICKS(10));
        if (len > 0) {
            switch (rx_state) {
                case 0: if (b == 0xAA) rx_state = 1; break;
                case 1: 
                    if (b == 0xBB) rx_state = 2; 
                    else if (b == 0xAA) rx_state = 1;
                    else rx_state = 0;
                    break;
                case 2: 
                    rx_len = b; 
                    if (rx_len != expected_rx_len && expected_rx_len != 0xFF) rx_state = 0;
                    else rx_state = 3; 
                    break;
                case 3: 
                    rx_cmd = b; 
                    rx_chk = rx_len ^ rx_cmd;
                    rx_idx = 0;
                    if (rx_len == 0) rx_state = 5;
                    else rx_state = 4;
                    break;
                case 4:
                    if (rx_payload != NULL && rx_idx < rx_len) {
                        rx_payload[rx_idx] = b;
                    }
                    rx_chk ^= b;
                    rx_idx++;
                    if (rx_idx >= rx_len) rx_state = 5;
                    break;
                case 5:
                    if (b == rx_chk && rx_cmd == cmd) {
                        return ESP_OK; // Success!
                    }
                    rx_state = 0; // Checksum failed, back to start
                    break;
            }
        }
    }
    return ESP_ERR_TIMEOUT;
}

esp_err_t bms_master_req_voltages(bms_voltages_t *out) {
    uint8_t rx_buf[18];
    esp_err_t err = send_and_receive(CMD_GET_VOLTAGES, NULL, 0, rx_buf, 18);
    if (err == ESP_OK && out != NULL) {
        for (int i=0; i<8; i++) {
            memcpy(&out->cells_mv[i], &rx_buf[i*2], 2);
        }
        memcpy(&out->pack_mv, &rx_buf[16], 2);
    }
    return err;
}

esp_err_t bms_master_req_temps(bms_temps_t *out) {
    uint8_t rx_buf[18];
    esp_err_t err = send_and_receive(CMD_GET_TEMPS, NULL, 0, rx_buf, 18);
    if (err == ESP_OK && out != NULL) {
        for (int i=0; i<8; i++) {
            memcpy(&out->cells_x10[i], &rx_buf[i*2], 2);
        }
        memcpy(&out->board_x10, &rx_buf[16], 2);
    }
    return err;
}

esp_err_t bms_master_req_ir(bms_ir_t *out) {
    uint8_t rx_buf[16];
    esp_err_t err = send_and_receive(CMD_GET_IR, NULL, 0, rx_buf, 16);
    if (err == ESP_OK && out != NULL) {
        for (int i=0; i<8; i++) {
            memcpy(&out->cells_mohm[i], &rx_buf[i*2], 2);
        }
    }
    return err;
}

esp_err_t bms_master_req_status(bms_status_t *out) {
    uint8_t rx_buf[6];
    esp_err_t err = send_and_receive(CMD_GET_STATUS, NULL, 0, rx_buf, 6);
    if (err == ESP_OK && out != NULL) {
        out->state = rx_buf[0];
        out->cell_id = rx_buf[1];
        memcpy(&out->dcdc_i_ma, &rx_buf[2], 2);
        memcpy(&out->dcdc_v_mv, &rx_buf[4], 2);
    }
    return err;
}

esp_err_t bms_master_req_config(bms_config_t *out) {
    uint8_t rx_buf[20];
    esp_err_t err = send_and_receive(CMD_GET_CONFIG, NULL, 0, rx_buf, 20);
    if (err == ESP_OK && out != NULL) {
        memcpy(&out->delta_cv, &rx_buf[0], 2);
        memcpy(&out->current_ca, &rx_buf[2], 2);
        memcpy(&out->overtemp_c, &rx_buf[4], 2);
        memcpy(&out->balance_ms, &rx_buf[6], 4);
        memcpy(&out->relax_ms, &rx_buf[10], 4);
        memcpy(&out->vset_mv, &rx_buf[14], 2);
        memcpy(&out->ovp_mv, &rx_buf[16], 2);
        memcpy(&out->ocp_ma, &rx_buf[18], 2);
    }
    return err;
}

esp_err_t bms_master_set_config(const bms_config_t *cfg) {
    uint8_t tx_buf[20];
    memcpy(&tx_buf[0], &cfg->delta_cv, 2);
    memcpy(&tx_buf[2], &cfg->current_ca, 2);
    memcpy(&tx_buf[4], &cfg->overtemp_c, 2);
    memcpy(&tx_buf[6], &cfg->balance_ms, 4);
    memcpy(&tx_buf[10], &cfg->relax_ms, 4);
    memcpy(&tx_buf[14], &cfg->vset_mv, 2);
    memcpy(&tx_buf[16], &cfg->ovp_mv, 2);
    memcpy(&tx_buf[18], &cfg->ocp_ma, 2);

    uint8_t rx_buf[20];
    return send_and_receive(CMD_SET_CONFIG, tx_buf, 20, rx_buf, 20);
}
