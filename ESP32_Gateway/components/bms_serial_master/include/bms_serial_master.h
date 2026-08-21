#pragma once

#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"
#include "driver/uart.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint16_t cells_mv[8];
    uint16_t pack_mv;
} bms_voltages_t;

typedef struct {
    int16_t cells_x10[8];
    int16_t board_x10;
} bms_temps_t;

typedef struct {
    uint16_t cells_mohm[8];
} bms_ir_t;

typedef struct {
    uint8_t state;
    uint8_t cell_id;
    uint16_t dcdc_i_ma;
    uint16_t dcdc_v_mv;
} bms_status_t;

typedef struct {
    uint16_t delta_cv;
    uint16_t current_ca;
    uint16_t overtemp_c;
    uint32_t balance_ms;
    uint32_t relax_ms;
    uint16_t vset_mv;
    uint16_t ovp_mv;
    uint16_t ocp_ma;
} bms_config_t;

// Khởi tạo Master với UART port
void bms_master_init(uart_port_t uart_num);

// Các hàm lấy dữ liệu (trả về ESP_OK nếu nhận và pass checksum)
esp_err_t bms_master_req_voltages(bms_voltages_t *out);
esp_err_t bms_master_req_temps(bms_temps_t *out);
esp_err_t bms_master_req_ir(bms_ir_t *out);
esp_err_t bms_master_req_status(bms_status_t *out);

// Các hàm Cấu hình
esp_err_t bms_master_req_config(bms_config_t *out);
esp_err_t bms_master_set_config(const bms_config_t *cfg);

#ifdef __cplusplus
}
#endif
