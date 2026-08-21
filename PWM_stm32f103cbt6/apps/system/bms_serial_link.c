#include "bms_serial_link.h"
#include "usart.h"
#include "bms_data.h"
#include "blc_control.h"
#include "dcdc_power.h"
#include "board_ntc.h"
#include "dwin.h"
#include "dwin_config.h"
#include <string.h>

#define SLINK_HEADER_1 0xAA
#define SLINK_HEADER_2 0xBB

#define CMD_GET_VOLTAGES 0x10
#define CMD_GET_TEMPS    0x11
#define CMD_GET_IR       0x12
#define CMD_GET_STATUS   0x13
#define CMD_GET_CONFIG   0x14
#define CMD_SET_CONFIG   0x20

typedef enum {
    OTA_STATE_IDLE = 0,
    OTA_STATE_WAIT_SAFE
} OtaState_t;

typedef enum {
    RX_STATE_HEADER1 = 0,
    RX_STATE_HEADER2,
    RX_STATE_LENGTH,
    RX_STATE_COMMAND,
    RX_STATE_PAYLOAD,
    RX_STATE_CHECKSUM
} RxState_t;

static UART_HandleTypeDef *s_huart = NULL;
static OtaState_t s_ota_state = OTA_STATE_IDLE;
static RxState_t s_rx_state = RX_STATE_HEADER1;

static uint8_t s_rx_len = 0;
static uint8_t s_rx_cmd = 0;
static uint8_t s_rx_payload[64];
static uint8_t s_rx_idx = 0;
static uint8_t s_rx_checksum = 0;

void BMS_Serial_Link_Init(UART_HandleTypeDef *huart) {
    s_huart = huart;
    s_ota_state = OTA_STATE_IDLE;
    s_rx_state = RX_STATE_HEADER1;
}

static void send_response(uint8_t cmd, const uint8_t *payload, uint8_t len) {
    if (!s_huart) return;
    
    uint8_t header[4];
    header[0] = SLINK_HEADER_1;
    header[1] = SLINK_HEADER_2;
    header[2] = len;
    header[3] = cmd;
    
    uint8_t checksum = len ^ cmd;
    for (uint8_t i = 0; i < len; i++) {
        checksum ^= payload[i];
    }
    
    // Gửi toàn bộ dữ liệu ra USART1 (sẽ block cho tới khi xong)
    HAL_UART_Transmit(s_huart, header, 4, 10);
    if (len > 0 && payload != NULL) {
        HAL_UART_Transmit(s_huart, (uint8_t*)payload, len, 50);
    }
    HAL_UART_Transmit(s_huart, &checksum, 1, 10);
    
    // Xóa bộ đệm RX ngay sau khi TX để chống hiện tượng Local Echo 
    // trên các mạch có chung chân TX/RX hoặc có rò điện chéo.
    usart1_flush();
    s_rx_state = RX_STATE_HEADER1;
}

static void process_command(void) {
    switch (s_rx_cmd) {
        case CMD_GET_VOLTAGES: {
            uint8_t payload[18];
            for (int i = 0; i < 8; i++) {
                uint16_t v = g_bms.cell_voltage_mv[i];
                memcpy(&payload[i * 2], &v, 2);
            }
            uint16_t pack = g_bms.pack_voltage_mv;
            memcpy(&payload[16], &pack, 2);
            send_response(CMD_GET_VOLTAGES, payload, 18);
            break;
        }
        case CMD_GET_TEMPS: {
            uint8_t payload[18];
            for (int i = 0; i < 8; i++) {
                int16_t t = g_bms.cell_temp_x10[i];
                memcpy(&payload[i * 2], &t, 2);
            }
            int16_t bt = g_bms.board_temp_x10;
            memcpy(&payload[16], &bt, 2);
            send_response(CMD_GET_TEMPS, payload, 18);
            break;
        }
        case CMD_GET_IR: {
            uint8_t payload[16];
            for (int i = 0; i < 8; i++) {
                uint16_t r = g_bms.cell_resistance_mohm[i];
                memcpy(&payload[i * 2], &r, 2);
            }
            send_response(CMD_GET_IR, payload, 16);
            break;
        }
        case CMD_GET_STATUS: {
            uint8_t payload[6];
            const BLC_Control_t *ctrl = BLC_Control_GetState();
            payload[0] = (uint8_t)ctrl->state;
            payload[1] = ctrl->target_index;
            int16_t dcdc_i = g_bms.dcdc_current_ma;
            uint16_t dcdc_v = g_bms.dcdc_voltage_mv;
            memcpy(&payload[2], &dcdc_i, 2);
            memcpy(&payload[4], &dcdc_v, 2);
            send_response(CMD_GET_STATUS, payload, 6);
            break;
        }
        case CMD_GET_CONFIG: {
            uint8_t payload[20];
            const BLC_Control_t *ctrl = BLC_Control_GetState();
            DCDC_RuntimeConfig_t dcdc_cfg;
            DCDC_PowerGetConfig(&dcdc_cfg);
            board_ntc_status_t ntc;
            board_ntc_get_status(&ntc);
            
            uint16_t set_delta_cv = ctrl->delta_threshold_mv / 10;
            uint16_t set_current_ca = dcdc_cfg.current_max_ma / 10;
            uint16_t set_overtemp_c = ntc.max_temperature_x10 / 10;
            uint32_t balance_time = ctrl->balance_config_time_ms;
            uint32_t relax_time = ctrl->balance_relax_time_ms;
            uint16_t set_voltage_mv = (uint16_t)dcdc_cfg.voltage_setpoint_mv;
            uint16_t set_ovp_mv = (uint16_t)dcdc_cfg.overvoltage_limit_mv;
            uint16_t set_ocp_ma = (uint16_t)dcdc_cfg.overcurrent_limit_ma;
            
            memcpy(&payload[0], &set_delta_cv, 2);
            memcpy(&payload[2], &set_current_ca, 2);
            memcpy(&payload[4], &set_overtemp_c, 2);
            memcpy(&payload[6], &balance_time, 4);
            memcpy(&payload[10], &relax_time, 4);
            memcpy(&payload[14], &set_voltage_mv, 2);
            memcpy(&payload[16], &set_ovp_mv, 2);
            memcpy(&payload[18], &set_ocp_ma, 2);
            
            send_response(CMD_GET_CONFIG, payload, 20);
            break;
        }
        case CMD_SET_CONFIG: {
            if (s_rx_len == 20) {
                uint16_t set_delta_cv, set_current_ca, set_overtemp_c;
                uint32_t balance_time, relax_time;
                uint16_t set_voltage_mv, set_ovp_mv, set_ocp_ma;
                
                memcpy(&set_delta_cv, &s_rx_payload[0], 2);
                memcpy(&set_current_ca, &s_rx_payload[2], 2);
                memcpy(&set_overtemp_c, &s_rx_payload[4], 2);
                memcpy(&balance_time, &s_rx_payload[6], 4);
                memcpy(&relax_time, &s_rx_payload[10], 4);
                memcpy(&set_voltage_mv, &s_rx_payload[14], 2);
                memcpy(&set_ovp_mv, &s_rx_payload[16], 2);
                memcpy(&set_ocp_ma, &s_rx_payload[18], 2);
                
                BLC_Control_SetBalanceConfig(balance_time, set_delta_cv * 10UL, relax_time);
                
                DCDC_RuntimeConfig_t dcdc_cfg;
                DCDC_PowerGetConfig(&dcdc_cfg);
                dcdc_cfg.current_max_ma = set_current_ca * 10;
                dcdc_cfg.voltage_setpoint_mv = set_voltage_mv;
                dcdc_cfg.overvoltage_limit_mv = set_ovp_mv;
                dcdc_cfg.overcurrent_limit_ma = set_ocp_ma;
                DCDC_PowerSetConfig(&dcdc_cfg);
                
                board_ntc_set_max_temperature_x10(set_overtemp_c * 10);
                
                // --- BỔ SUNG LƯU FLASH VÀ CẬP NHẬT MÀN HÌNH DWIN ---
                DWIN_BlcConfig_t dwin_cfg;
                if (DWIN_ConfigLoad(&dwin_cfg)) {
                    dwin_cfg.delta_voltage_cV = set_delta_cv;
                    dwin_cfg.balance_current_cA = set_current_ca;
                    dwin_cfg.overtemperature_c = set_overtemp_c;
                    DWIN_ConfigSave(&dwin_cfg);
                }
                
                DWIN_WriteWords(0x1029U, &set_delta_cv, 1);
                DWIN_WriteWords(0x1030U, &set_current_ca, 1);
                DWIN_WriteWords(0x1031U, &set_overtemp_c, 1);
                // ---------------------------------------------------
                
                // Trả về chính cấu hình đó để xác nhận (ACK)
                send_response(CMD_SET_CONFIG, s_rx_payload, 20);
            }
            break;
        }
        default:
            break; // Bỏ qua mã lệnh không xác định
    }
}

void BMS_Serial_Link_Poll(void) {
    if (s_huart == NULL) return;
    
    // Pha chờ xả điện để OTA
    if (s_ota_state == OTA_STATE_WAIT_SAFE) {
        const BLC_Control_t *state = BLC_Control_GetState();
        if (state->state == BLC_CONTROL_MEAS_IDLE && !state->balance_active) {
            HAL_Delay(50);
            __HAL_RCC_PWR_CLK_ENABLE();
            __HAL_RCC_BKP_CLK_ENABLE();
            HAL_PWR_EnableBkUpAccess();
            BKP->DR1 = 0x55AA;
            NVIC_SystemReset();
        }
        return; // Đang chờ OTA thì chặn đọc lệnh khác
    }

    // Đọc khung truyền MQTT
    while (usart1_rx_available() > 0) {
        uint8_t rx_buf;
        if (usart1_rx(&rx_buf, 1) != 1) break;
        
        // Nhận diện mã OTA (0x55) ưu tiên
        if (s_rx_state == RX_STATE_HEADER1 && rx_buf == 0x55) {
            const char ack[] = "RST\r\n";
            HAL_UART_Transmit(s_huart, (uint8_t*)ack, sizeof(ack)-1, 50);
            BLC_Control_Suspend();
            s_ota_state = OTA_STATE_WAIT_SAFE;
            return;
        }
        
        switch (s_rx_state) {
            case RX_STATE_HEADER1:
                if (rx_buf == SLINK_HEADER_1) s_rx_state = RX_STATE_HEADER2;
                break;
                
            case RX_STATE_HEADER2:
                if (rx_buf == SLINK_HEADER_2) {
                    s_rx_state = RX_STATE_LENGTH;
                } else if (rx_buf == SLINK_HEADER_1) {
                    // Nếu là 0xAA 0xAA thì ở lại
                } else {
                    s_rx_state = RX_STATE_HEADER1;
                }
                break;
                
            case RX_STATE_LENGTH:
                s_rx_len = rx_buf;
                if (s_rx_len > sizeof(s_rx_payload)) {
                    s_rx_state = RX_STATE_HEADER1; // Chống tràn bộ đệm
                } else {
                    s_rx_state = RX_STATE_COMMAND;
                }
                break;
                
            case RX_STATE_COMMAND:
                s_rx_cmd = rx_buf;
                s_rx_checksum = s_rx_len ^ s_rx_cmd;
                s_rx_idx = 0;
                if (s_rx_len == 0) {
                    s_rx_state = RX_STATE_CHECKSUM;
                } else {
                    s_rx_state = RX_STATE_PAYLOAD;
                }
                break;
                
            case RX_STATE_PAYLOAD:
                s_rx_payload[s_rx_idx++] = rx_buf;
                s_rx_checksum ^= rx_buf;
                if (s_rx_idx >= s_rx_len) {
                    s_rx_state = RX_STATE_CHECKSUM;
                }
                break;
                
            case RX_STATE_CHECKSUM:
                if (rx_buf == s_rx_checksum) {
                    process_command();
                }
                s_rx_state = RX_STATE_HEADER1;
                break;
        }
    }
}
