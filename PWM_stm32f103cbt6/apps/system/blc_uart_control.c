#include "blc_uart_control.h"

#include "blc_control.h"
#include "board_ntc.h"
#include "blc_v4_observer.h"
#include "blc_v41_observer.h"
#include "blc_service.h"
#include "dcdc_current.h"
#include "dcdc_power.h"
#include "dcdc_voltage.h"
#include "dwin.h"
#include "logger.h"
#include "usart.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define UART_COMMAND_MAX_LENGTH 64U
#define DCDC_SETUP_CC_VALUE_COUNT 7U
#define DCDC_SETUP_CC_CV_VALUE_COUNT 8U
#define DCDC_SETUP_VALUE_CAPACITY 9U
#define DCDC_TRACE_DEFAULT_RATE_HZ 20U
#define DCDC_TRACE_MIN_RATE_HZ 1U
#define DCDC_TRACE_MAX_RATE_HZ 50U

static uint8_t s_command[UART_COMMAND_MAX_LENGTH];
static uint8_t s_command_length;

static bool is_space(uint8_t byte)
{
    return byte == (uint8_t)' ' || byte == (uint8_t)'\t';
}

static void uppercase_command(void)
{
    for (uint8_t index = 0U; index < s_command_length; index++) {
        if (s_command[index] >= (uint8_t)'a' &&
            s_command[index] <= (uint8_t)'z') {
            s_command[index] = (uint8_t)(s_command[index] -
                                         ((uint8_t)'a' - (uint8_t)'A'));
        }
    }
}

static char *next_token(char **cursor)
{
    char *token;

    while (**cursor == ' ' || **cursor == '\t') {
        (*cursor)++;
    }
    if (**cursor == '\0') {
        return NULL;
    }
    token = *cursor;
    while (**cursor != '\0' && **cursor != ' ' && **cursor != '\t') {
        (*cursor)++;
    }
    if (**cursor != '\0') {
        **cursor = '\0';
        (*cursor)++;
    }
    return token;
}

static bool parse_uint32(const char *text, uint32_t *value)
{
    char *end;
    unsigned long parsed;

    if (text == NULL || value == NULL || *text == '\0') {
        return false;
    }
    parsed = strtoul(text, &end, 10);
    if (*end != '\0' || parsed > UINT32_MAX) {
        return false;
    }
    *value = (uint32_t)parsed;
    return true;
}

static void process_single_byte(uint8_t byte)
{
    if (byte >= (uint8_t)'1' && byte <= (uint8_t)'8') {
        const uint8_t channel = (uint8_t)(byte - (uint8_t)'0');
        if (BLC_Control_RequestMeasurementCell(channel)) {
            LOGI("BLC", "UART measurement request channel=%u\r\n",
                 (unsigned)channel);
        } else {
            LOGW("BLC", "measurement busy active_channel=%u\r\n",
                 (unsigned)BLC_Control_GetState()->measurement_channel);
        }
    } else if (byte == (uint8_t)'0') {
        if (BLC_Control_RequestMeasurementStop()) {
            LOGI("BLC", "UART measurement stop\r\n");
        } else {
            LOGW("BLC", "UART measurement stop rejected\r\n");
        }
    }
}

static void print_blc_status(void)
{
    const BLC_Control_t *state = BLC_Control_GetState();
    const BLC_HandleTypeDef *route = BLC_Service_GetHandle();
    const BLC_V4_PulseRecord_t *v4 = BLC_V4_GetRecord();
    const BLC_V41_Observer_t *v41 = BLC_V41_GetStatus();
    const BLC_IrConfig_t *ir_config = BLC_Ir_GetConfig();
    const BLC_NtcConfig_t *ntc_config = BLC_Ntc_GetConfig();
    DCDC_PowerStatus_t dcdc_status = {0};

    if (state == NULL) {
        LOGW("BLC", "status unavailable\r\n");
        return;
    }
    (void)DCDC_PowerGetStatus(&dcdc_status);
    LOGI("BLC", "status state=%u target=%u channel=%u scan=%u auto=%u "
         "auto_ms=%lums meas_auto=%u meas_ch=%u meas_ms=%lums valid=0x%02x "
         "owner=%u logical=0x%04x en=%u min_cell=%u min=%umV "
         "max_cell=%u max=%umV delta=%umV time=%lums cfg_time=%lums "
         "relax=%lums "
         "delta_threshold=%umV "
         "scans=%lu dcdc=%u fault=%u duty=%u iref=%ld ilim=%ld "
         "protection=%u/%u last_protection=%u lockout=%u recovery_ms=%lu "
         "adc_errors=%lu route_errors=%lu scan_gen=%lu v4_state=%u "
         "v4_pulse=%lu v4_valid=%u v4_flags=0x%08lx\r\n",
         (unsigned)state->state,
         (unsigned)(state->target_index + 1u),
         (unsigned)state->measurement_channel,
         (unsigned)state->scan_active,
         (unsigned)state->scan_auto,
         (unsigned long)state->scan_auto_interval_ms,
         (unsigned)state->measurement_auto,
         (unsigned)state->measurement_auto_channel,
         (unsigned long)state->measurement_auto_interval_ms,
         (unsigned)state->cell_valid_mask,
         (unsigned)(route != NULL ? BLC_GetOwner(route) : BLC_OWNER_NONE),
         (unsigned)(route != NULL ? BLC_GetLogicalOutput(route) : 0u),
         (unsigned)((route != NULL &&
                     (BLC_GetLogicalOutput(route) & BLC_BIT_EN) != 0u)),
         (unsigned)(state->target_index + 1u),
         (unsigned)((state->cell_valid_mask &
                     (uint8_t)(1u << state->target_index))
                        ? state->cell_voltage_mv[state->target_index] : 0u),
         (unsigned)(state->max_index + 1u),
         (unsigned)((state->cell_valid_mask &
                     (uint8_t)(1u << state->max_index))
                        ? state->cell_voltage_mv[state->max_index] : 0u),
         (unsigned)g_bms.cell_voltage_diff_mv,
         (unsigned long)state->balance_time_ms,
         (unsigned long)state->balance_config_time_ms,
         (unsigned long)state->balance_elapsed_ms,
         (unsigned long)state->balance_relax_time_ms,
         (unsigned)state->delta_threshold_mv,
         (unsigned long)state->scan_count,
         (unsigned)dcdc_status.state,
         (unsigned)dcdc_status.fault,
         (unsigned)dcdc_status.duty_permille,
         (long)dcdc_status.current_reference_ma,
         (long)dcdc_status.current_reference_limit_ma,
         (unsigned)dcdc_status.protection_trip_count,
         (unsigned)DCDC_PROTECTION_MAX_CONSECUTIVE_TRIPS,
         (unsigned)dcdc_status.last_protection_fault,
         (unsigned)dcdc_status.protection_lockout,
         (unsigned long)dcdc_status.recovery_remaining_ms,
         (unsigned long)state->adc_error_count,
         (unsigned long)state->route_error_count,
         (unsigned long)state->scan_generation,
         (unsigned)BLC_V4_GetState(),
         (unsigned long)(v4 != NULL ? v4->pulse_id : 0u),
         (unsigned)(v4 != NULL && v4->response_valid),
         (unsigned long)(v4 != NULL ? v4->learning_flags : 0u));
    if (ir_config != NULL) {
        LOGI("BLCIR", "config gain_x10=%u min_current=%umA\r\n",
             (unsigned)ir_config->gain_x10,
             (unsigned)ir_config->min_current_ma);
    }
    for (uint8_t cell = 1U; cell <= BLC_IR_CELL_COUNT; ++cell) {
        const BLC_IrRecord_t *ir_record = BLC_Ir_GetRecord(cell);
        if (ir_record == NULL) {
            continue;
        }
        LOGI("BLCIR", "cell=%u valid=%u r=%ldmOhm load=%u/%umV "
             "i=%ldmA span=%umV samples=%u pulse=%lu flags=0x%08lx\r\n",
             (unsigned)cell, ir_record->valid ? 1U : 0U,
             (long)ir_record->resistance_mohm,
             (unsigned)ir_record->vrc_loaded_raw,
             (unsigned)ir_record->vrc_loaded_mv,
             (long)ir_record->current_ma,
             (unsigned)ir_record->vrc_span_mv,
             (unsigned)ir_record->sample_count,
             (unsigned long)ir_record->pulse_id,
             (unsigned long)ir_record->flags);
    }
    if (ntc_config != NULL) {
        LOGI("BLCNTC", "config r25=%luOhm beta=%lu pullup=%luOhm provisional=%u\r\n",
             (unsigned long)ntc_config->r25_ohm, (unsigned long)ntc_config->beta,
             (unsigned long)BLC_NTC_PULLUP_OHM, ntc_config->provisional ? 1U : 0U);
    }
    for (uint8_t cell = 1U; cell <= BLC_NTC_CELL_COUNT; ++cell) {
        const BLC_NtcRecord_t *ntc_record = BLC_Ntc_GetRecord(cell);
        if (ntc_record == NULL) continue;
        LOGI("BLCNTC", "cell=%u valid=%u raw=%u r=%luOhm temp=%ld/%ldx0.1C span=%u flags=0x%08lx\r\n",
             (unsigned)cell, ntc_record->valid ? 1U : 0U,
             (unsigned)ntc_record->raw, (unsigned long)ntc_record->resistance_ohm,
             (long)ntc_record->temperature_x10,
             (long)ntc_record->temperature_filtered_x10,
             (unsigned)ntc_record->sample_span_raw,
             (unsigned long)ntc_record->flags);
    }
    if (v41 != NULL) {
        LOGI("BLC", "v41 valid=%lu rejected=%lu q_ema=%lld "
             "improvement_ema=%ld response_ema=%lld quality=%u flags=0x%08lx\r\n",
             (unsigned long)v41->valid_count,
             (unsigned long)v41->rejected_count,
             (long long)v41->q_ema_mA_us,
             (long)v41->improvement_ema_mv,
             (long long)v41->response_ema_x1e9,
             v41->quality_valid ? 1U : 0U,
             (unsigned long)v41->last_learning_flags);
    }
}

static void print_board_ntc_status(void)
{
    board_ntc_status_t status;

    if (!board_ntc_get_status(&status)) {
        LOGW("BOARD_NTC", "status unavailable\r\n");
        return;
    }
    LOGI("BOARD_NTC", "valid=%u raw=%u resistance=%luOhm temp=%ld.%ldC "
         "max=%ld.%ldC tripped=%u flags=0x%08lx timestamp=%lums\r\n",
         status.valid ? 1U : 0U,
         (unsigned)status.raw,
         (unsigned long)status.resistance_ohm,
         (long)(status.temperature_x10 / 10),
         (long)(status.temperature_x10 < 0 ?
                -(status.temperature_x10 % 10) :
                status.temperature_x10 % 10),
         (long)(status.max_temperature_x10 / 10),
         (long)(status.max_temperature_x10 % 10),
         status.protection_tripped ? 1U : 0U,
         (unsigned long)status.flags,
         (unsigned long)status.timestamp_ms);
}

static void process_blc_command(char *line)
{
    char *cursor = line;
    char *root = next_token(&cursor);
    char *command = next_token(&cursor);
    char *value;
    uint32_t parsed;

    if (root == NULL || command == NULL || strcmp(root, "BLC") != 0) {
        LOGW("BLC", "invalid command\r\n");
        return;
    }

    if (strcmp(command, "SCAN") == 0) {
        value = next_token(&cursor);
        if (value == NULL) {
            LOGI("BLC", "scan %s\r\n",
                 BLC_Control_RequestScan() ? "accepted" : "rejected");
            return;
        }
        if (strcmp(value, "AUTO") == 0) {
            value = next_token(&cursor);
            if (value != NULL && next_token(&cursor) == NULL &&
                parse_uint32(value, &parsed)) {
                LOGI("BLC", "scan auto interval=%lums %s\r\n",
                     (unsigned long)parsed,
                     BLC_Control_RequestScanAuto(parsed) ?
                     "accepted" : "rejected");
                return;
            }
        } else if (strcmp(value, "STOP") == 0 &&
                   next_token(&cursor) == NULL) {
            LOGI("BLC", "scan auto stop %s\r\n",
                 BLC_Control_RequestScanAutoStop() ?
                 "accepted" : "rejected");
            return;
        }
    }

    if (strcmp(command, "MEASURE") == 0) {
        value = next_token(&cursor);
        if (value != NULL && strcmp(value, "AUTO") == 0) {
            char *channel_text = next_token(&cursor);
            char *interval_text = next_token(&cursor);
            uint32_t channel;
            uint32_t interval;
            if (channel_text != NULL && interval_text != NULL &&
                next_token(&cursor) == NULL &&
                parse_uint32(channel_text, &channel) &&
                parse_uint32(interval_text, &interval) && channel <= 255u) {
                LOGI("BLC", "measurement auto cell=%lu interval=%lums %s\r\n",
                     (unsigned long)channel,
                     (unsigned long)interval,
                     BLC_Control_RequestMeasurementAuto((uint8_t)channel,
                                                         interval) ?
                     "accepted" : "rejected");
                return;
            }
        }
        if (value != NULL && strcmp(value, "STOP") == 0 &&
            next_token(&cursor) == NULL) {
            LOGI("BLC", "measurement stop %s\r\n",
                 BLC_Control_RequestMeasurementStop() ?
                 "accepted" : "rejected");
            return;
        }
        if (value != NULL && next_token(&cursor) == NULL &&
            parse_uint32(value, &parsed) && parsed >= 1u && parsed <= 8u) {
            LOGI("BLC", "measurement cell=%lu %s\r\n",
                 (unsigned long)parsed,
                 BLC_Control_RequestMeasurementCell((uint8_t)parsed) ?
                 "accepted" : "rejected");
            return;
        }
    }

    if (strcmp(command, "BALANCE") == 0) {
        value = next_token(&cursor);
        if (value != NULL && strcmp(value, "CONFIG") == 0) {
            char *time_text = next_token(&cursor);
            char *delta_text = next_token(&cursor);
            char *relax_text = next_token(&cursor);
            uint32_t balance_time;
            uint32_t delta_mv;
            uint32_t relax_time;
            if (time_text != NULL && delta_text != NULL &&
                relax_text != NULL && next_token(&cursor) == NULL &&
                parse_uint32(time_text, &balance_time) &&
                parse_uint32(delta_text, &delta_mv) &&
                parse_uint32(relax_text, &relax_time)) {
                LOGI("BLC", "balance config time=%lums delta=%lumV "
                     "relax=%lums %s\r\n",
                     (unsigned long)balance_time,
                     (unsigned long)delta_mv,
                     (unsigned long)relax_time,
                     BLC_Control_SetBalanceConfig(balance_time, delta_mv,
                                                   relax_time) ?
                     "accepted" : "rejected");
                return;
            }
        } else if (value != NULL && strcmp(value, "START") == 0) {
            value = next_token(&cursor);
            if (value == NULL) {
                LOGI("BLC", "balance start configured %s\r\n",
                     BLC_Control_RequestBalanceStart(0u) ?
                     "accepted" : "rejected");
                return;
            }
            if (next_token(&cursor) == NULL && parse_uint32(value, &parsed)) {
                LOGI("BLC", "balance start time=%lums %s\r\n",
                     (unsigned long)parsed,
                     BLC_Control_RequestBalanceStart(parsed) ?
                     "accepted" : "rejected");
                return;
            }
        } else if (value != NULL && strcmp(value, "STOP") == 0 &&
                   next_token(&cursor) == NULL) {
            LOGI("BLC", "balance stop %s\r\n",
                 BLC_Control_RequestBalanceStop() ? "accepted" : "rejected");
            return;
        } else if (value != NULL && strcmp(value, "RELAX_MS") == 0) {
            value = next_token(&cursor);
            if (value != NULL && next_token(&cursor) == NULL &&
                parse_uint32(value, &parsed)) {
                LOGI("BLC", "balance relax=%lums %s\r\n",
                     (unsigned long)parsed,
                     BLC_Control_SetBalanceRelaxTimeMs(parsed) ?
                     "accepted" : "rejected");
                return;
            }
        }
    }

    if (strcmp(command, "DELTA_MV") == 0) {
        value = next_token(&cursor);
        if (value != NULL && next_token(&cursor) == NULL &&
            parse_uint32(value, &parsed)) {
            LOGI("BLC", "delta threshold=%lumV %s\r\n",
                 (unsigned long)parsed,
                 BLC_Control_SetDeltaThresholdMv(parsed) ?
                 "accepted" : "rejected");
            return;
        }
    }

    if (strcmp(command, "IR") == 0) {
        value = next_token(&cursor);
        if (value != NULL && strcmp(value, "CONFIG") == 0) {
            char *gain_text = next_token(&cursor);
            char *current_text = next_token(&cursor);
            uint32_t gain_x10;
            uint32_t min_current_ma;
            if (gain_text != NULL && current_text != NULL &&
                next_token(&cursor) == NULL &&
                parse_uint32(gain_text, &gain_x10) &&
                parse_uint32(current_text, &min_current_ma)) {
                LOGI("BLCIR", "config gain_x10=%lu min_current=%lumA %s\r\n",
                     (unsigned long)gain_x10,
                     (unsigned long)min_current_ma,
                     BLC_Control_SetIrConfig(gain_x10, min_current_ma) ?
                     "accepted" : "rejected");
                return;
            }
        }
    }

    if (strcmp(command, "NTC") == 0) {
        value = next_token(&cursor);
        if (value != NULL && strcmp(value, "SCAN") == 0 &&
            next_token(&cursor) == NULL) {
            LOGI("BLCNTC", "scan %s\r\n",
                 BLC_Control_RequestNtcScan() ? "accepted" : "rejected");
            return;
        }
        if (value != NULL && strcmp(value, "CONFIG") == 0) {
            char *r25_text = next_token(&cursor);
            char *beta_text = next_token(&cursor);
            uint32_t r25_ohm;
            uint32_t beta;
            if (r25_text != NULL && beta_text != NULL &&
                next_token(&cursor) == NULL && parse_uint32(r25_text, &r25_ohm) &&
                parse_uint32(beta_text, &beta)) {
                LOGI("BLCNTC", "config r25=%luOhm beta=%lu %s\r\n",
                     (unsigned long)r25_ohm, (unsigned long)beta,
                     BLC_Control_SetNtcConfig(r25_ohm, beta) ? "accepted" : "rejected");
                return;
            }
        }
    }

    if (strcmp(command, "BOARD") == 0) {
        value = next_token(&cursor);
        if (value != NULL && strcmp(value, "NTC") == 0) {
            value = next_token(&cursor);
            if (value != NULL && strcmp(value, "MAX") == 0) {
                value = next_token(&cursor);
                if (value != NULL && next_token(&cursor) == NULL &&
                    parse_uint32(value, &parsed)) {
                    LOGI("BOARD_NTC", "max=%lu.%luC %s\r\n",
                         (unsigned long)(parsed / 10U),
                         (unsigned long)(parsed % 10U),
                         board_ntc_set_max_temperature_x10(parsed) ?
                         "accepted" : "rejected");
                    return;
                }
            }
            if (value != NULL && strcmp(value, "STATUS") == 0 &&
                next_token(&cursor) == NULL) {
                print_board_ntc_status();
                return;
            }
        }
    }

    if (strcmp(command, "STOP") == 0 && next_token(&cursor) == NULL) {
        LOGI("BLC", "stop %s\r\n",
             BLC_Control_RequestMeasurementStop() ? "accepted" : "rejected");
        return;
    }

    if (strcmp(command, "STATUS") == 0 && next_token(&cursor) == NULL) {
        print_blc_status();
        return;
    }

    if (strcmp(command, "HELP") == 0 && next_token(&cursor) == NULL) {
        LOGI("BLC", "SCAN; SCAN AUTO <1000..60000ms>; SCAN STOP; STATUS; "
             "DELTA_MV <1..65535>; "
             "IR CONFIG <GAIN_X10> <MIN_CURRENT_MA>; "
             "NTC CONFIG <R25_OHM> <BETA>; NTC SCAN; "
             "BOARD NTC MAX <TEMP_X10>; BOARD NTC STATUS; "
             "BALANCE CONFIG <10..60000ms> <1..65535mV> "
             "<10..60000ms>; BALANCE START [time_ms]; "
             "BALANCE RELAX_MS <10..60000ms>; "
             "BALANCE STOP; MEASURE <1..8>; "
             "MEASURE AUTO <1..8> <1000..60000ms>; MEASURE STOP; STOP\r\n");
        return;
    }

    LOGW("BLC", "invalid command\r\n");
}

static bool update_dcdc_config(const char *name, const char *value)
{
    DCDC_RuntimeConfig_t config;
    uint32_t parsed;

    if (name == NULL || value == NULL || !DCDC_PowerGetConfig(&config)) {
        return false;
    }
    if (!parse_uint32(value, &parsed)) {
        return false;
    }

    if (strcmp(name, "DUTY_PERMILLE") == 0) {
        if (parsed > UINT16_MAX) {
            return false;
        }
        config.open_loop_duty_permille = (uint16_t)parsed;
    } else if (parsed > INT32_MAX) {
        return false;
    } else if (strcmp(name, "ISET_MA") == 0) {
        config.current_setpoint_ma = (int32_t)parsed;
    } else if (strcmp(name, "VSET_MV") == 0) {
        config.voltage_setpoint_mv = (int32_t)parsed;
    } else if (strcmp(name, "IMAX_MA") == 0) {
        config.current_max_ma = (int32_t)parsed;
    } else if (strcmp(name, "KP_I") == 0) {
        config.current_kp = (int32_t)parsed;
    } else if (strcmp(name, "KI_I") == 0) {
        config.current_ki = (int32_t)parsed;
    } else if (strcmp(name, "KP_V") == 0) {
        config.voltage_kp = (int32_t)parsed;
    } else if (strcmp(name, "KI_V") == 0) {
        config.voltage_ki = (int32_t)parsed;
    } else {
        return false;
    }

    if (!DCDC_PowerSetConfig(&config)) {
        LOGW("DCDC", "UART parameter rejected name=%s value=%lu\r\n",
             name, (unsigned long)parsed);
        return false;
    }
    LOGI("DCDC", "UART parameter accepted name=%s value=%lu\r\n",
         name, (unsigned long)parsed);
    return true;
}

static void process_dcdc_setup(char *cursor)
{
    char *mode;
    char *token;
    uint32_t value[DCDC_SETUP_VALUE_CAPACITY] = {0U};
    uint8_t value_count = 0U;
    bool cc_cv;
    DCDC_RuntimeConfig_t config;

    mode = next_token(&cursor);
    if (mode == NULL ||
        (strcmp(mode, "CC") != 0 && strcmp(mode, "CC_CV") != 0)) {
        LOGW("DCDC", "invalid SETUP mode\r\n");
        return;
    }
    cc_cv = strcmp(mode, "CC_CV") == 0;

    while ((token = next_token(&cursor)) != NULL &&
           value_count < DCDC_SETUP_VALUE_CAPACITY) {
        if (!parse_uint32(token, &value[value_count])) {
            LOGW("DCDC", "invalid SETUP value=%s\r\n", token);
            return;
        }
        if (value[value_count] > INT32_MAX) {
            LOGW("DCDC", "SETUP value exceeds signed range=%s\r\n", token);
            return;
        }
        value_count++;
    }

    if (next_token(&cursor) != NULL ||
        value_count != (cc_cv ? DCDC_SETUP_CC_CV_VALUE_COUNT
                              : DCDC_SETUP_CC_VALUE_COUNT) ||
        !DCDC_PowerGetConfig(&config)) {
        LOGW("DCDC", "invalid SETUP argument count\r\n");
        return;
    }

    if (cc_cv) {
        /* CC_CV order: VSET IMAX OVP OCP KP_I KI_I KP_V KI_V.
         * Iref is generated by the outer voltage PI, starting from zero. */
        config.voltage_setpoint_mv = (int32_t)value[0];
        config.current_max_ma = (int32_t)value[1];
        config.current_setpoint_ma = 0;
        config.overvoltage_limit_mv = (int32_t)value[2];
        config.overcurrent_limit_ma = (int32_t)value[3];
        config.current_kp = (int32_t)value[4];
        config.current_ki = (int32_t)value[5];
        config.voltage_kp = (int32_t)value[6];
        config.voltage_ki = (int32_t)value[7];
    } else {
        /* CC order: VSET IMAX ISET OVP OCP KP_I KI_I. */
        config.voltage_setpoint_mv = (int32_t)value[0];
        config.current_max_ma = (int32_t)value[1];
        config.current_setpoint_ma = (int32_t)value[2];
        config.overvoltage_limit_mv = (int32_t)value[3];
        config.overcurrent_limit_ma = (int32_t)value[4];
        config.current_kp = (int32_t)value[5];
        config.current_ki = (int32_t)value[6];
    }

    if (!DCDC_PowerSetConfig(&config)) {
        LOGW("DCDC", "SETUP rejected by config validation\r\n");
        return;
    }

    if (!DCDC_PowerSetMode(cc_cv ? DCDC_MODE_CC_CV : DCDC_MODE_CC)) {
        LOGW("DCDC", "SETUP mode rejected\r\n");
        return;
    }
    LOGI("DCDC", "SETUP %s accepted\r\n", mode);
}

static void process_dcdc_open_start(char *cursor)
{
    char *duty_text = next_token(&cursor);
    char *ovp_text = next_token(&cursor);
    char *ocp_text = next_token(&cursor);
    uint32_t duty;
    uint32_t ovp_mv;
    uint32_t ocp_ma;
    DCDC_RuntimeConfig_t config;

    if (BLC_Control_GetState()->balance_active) {
        LOGW("DCDC", "OPEN_START rejected: BLC balance owns power stage\r\n");
        return;
    }

    if (duty_text == NULL || ovp_text == NULL || ocp_text == NULL ||
        next_token(&cursor) != NULL || !parse_uint32(duty_text, &duty) ||
        !parse_uint32(ovp_text, &ovp_mv) ||
        !parse_uint32(ocp_text, &ocp_ma) ||
        duty > UINT16_MAX || ovp_mv > INT32_MAX || ocp_ma > INT32_MAX ||
        !DCDC_PowerGetConfig(&config)) {
        LOGW("DCDC", "invalid OPEN_START arguments; expected "
             "<DUTY_PERMILLE> <OVP_MV> <OCP_MA>\r\n");
        return;
    }

    config.open_loop_duty_permille = (uint16_t)duty;
    config.overvoltage_limit_mv = (int32_t)ovp_mv;
    config.overcurrent_limit_ma = (int32_t)ocp_ma;

    if (!DCDC_PowerSetConfig(&config) ||
        !DCDC_PowerSetMode(DCDC_MODE_OPEN_LOOP)) {
        LOGW("DCDC", "OPEN_START configuration rejected duty=%lu "
             "ovp=%lumV ocp=%lumA\r\n",
             (unsigned long)duty,
             (unsigned long)ovp_mv,
             (unsigned long)ocp_ma);
        return;
    }

    LOGI("DCDC", "OPEN_START duty=%lu ovp=%lumV ocp=%lumA %s\r\n",
         (unsigned long)duty,
         (unsigned long)ovp_mv,
         (unsigned long)ocp_ma,
         DCDC_PowerRequestStart() ? "accepted" : "rejected");
}

static void process_dcdc_calibration(char *cursor)
{
    char *kind = next_token(&cursor);
    char *offset_text = next_token(&cursor);
    char *gain_num_text = next_token(&cursor);
    char *gain_den_text = next_token(&cursor);
    uint32_t offset_raw;
    uint32_t gain_num;
    uint32_t gain_den;
    DCDC_AdcCalibration_t calibration = {0};

    if (kind == NULL || strcmp(kind, "CURRENT") != 0 ||
        gain_den_text == NULL || next_token(&cursor) != NULL ||
        !parse_uint32(offset_text, &offset_raw) ||
        !parse_uint32(gain_num_text, &gain_num) ||
        !parse_uint32(gain_den_text, &gain_den) || gain_num == 0U ||
        gain_den == 0U || offset_raw >= DCDC_ADC_RESOLUTION_COUNTS ||
        gain_num > DCDC_CURRENT_CAL_GAIN_MAX ||
        gain_den > DCDC_CURRENT_CAL_GAIN_MAX) {
        LOGW("DCDC", "invalid CAL CURRENT command\r\n");
        return;
    }

    calibration.current_offset_raw = (int32_t)offset_raw;
    calibration.current_gain_num = (int32_t)gain_num;
    calibration.current_gain_den = (int32_t)gain_den;
    calibration.valid = 1U;

    LOGI("DCDC", "CAL CURRENT %s\r\n",
         DCDC_PowerSetCurrentCalibration(&calibration)
             ? "accepted" : "rejected");
}

static bool s_periodic_status_enabled = false;
static uint32_t s_last_status_ms = 0U;
static uint32_t s_last_diag_ms = 0U;
static uint32_t s_last_diag_adc_count = 0U;
static uint32_t s_last_diag_cc_count = 0U;
static uint32_t s_last_diag_cv_count = 0U;
static bool s_trace_enabled = false;
static uint32_t s_trace_rate_hz = DCDC_TRACE_DEFAULT_RATE_HZ;
static uint32_t s_last_trace_ms = 0U;

static void print_dcdc_trace_sample(void)
{
    DCDC_PowerStatus_t status;
    DCDC_RuntimeConfig_t config;
    DCDC_CurrentSample_t current_sample;
    DCDC_VoltageSample_t voltage_sample;
    const bool has_status = DCDC_PowerGetStatus(&status);
    const bool has_config = DCDC_PowerGetConfig(&config);
    const bool has_current = dcdc_current_get_sample(&current_sample);
    const bool has_voltage = dcdc_voltage_get_sample(&voltage_sample);
    const BLC_Control_t *blc = BLC_Control_GetState();
    const BLC_HandleTypeDef *route = BLC_Service_GetHandle();
    const BLC_V4_PulseRecord_t *v4 = BLC_V4_GetRecord();
    const BLC_V41_Observer_t *v41 = BLC_V41_GetStatus();
    const int32_t iref = has_status ? status.current_reference_ma : 0;
    const int32_t vset = has_config ? config.voltage_setpoint_mv : 0;
    const int32_t iout = has_current ? current_sample.current_ma : 0;
    const int32_t vout = has_voltage ? (int32_t)voltage_sample.voltage_mv : 0;
    char line[64];

    /* Keep Teleplot frames free of logger prefixes.  Values are explicitly
     * zeroed when the corresponding sample is not valid, so a stale sample
     * cannot be mistaken for a current measurement. */
    (void)snprintf(line, sizeof(line), ">cc_iref:%ld\r\n", (long)iref);
    (void)logger_write(line);
    (void)snprintf(line, sizeof(line), ">cc_iout:%ld\r\n", (long)iout);
    (void)logger_write(line);
    (void)snprintf(line, sizeof(line), ">cc_error:%ld\r\n",
                   (long)(iref - iout));
    (void)logger_write(line);
    (void)snprintf(line, sizeof(line), ">cv_vset:%ld\r\n", (long)vset);
    (void)logger_write(line);
    (void)snprintf(line, sizeof(line), ">cv_vout:%ld\r\n", (long)vout);
    (void)logger_write(line);
    (void)snprintf(line, sizeof(line), ">cv_error:%ld\r\n",
                   (long)(vset - vout));
    (void)logger_write(line);
    (void)snprintf(line, sizeof(line), ">ctrl_ilim:%ld\r\n",
                   (long)(has_status ? status.current_reference_limit_ma : 0));
    (void)logger_write(line);
    (void)snprintf(line, sizeof(line), ">ctrl_iref:%ld\r\n",
                   (long)iref);
    (void)logger_write(line);
    (void)snprintf(line, sizeof(line), ">ctrl_duty:%u\r\n",
                   (unsigned)(has_status ? status.duty_permille : 0U));
    (void)logger_write(line);
    (void)snprintf(line, sizeof(line), ">ctrl_mode:%u\r\n",
                   (unsigned)(has_status ? status.mode : 0U));
    (void)logger_write(line);
    (void)snprintf(line, sizeof(line), ">ctrl_state:%u\r\n",
                   (unsigned)(has_status ? status.state : 0U));
    (void)logger_write(line);
    (void)snprintf(line, sizeof(line), ">ctrl_fault:%u\r\n",
                   (unsigned)(has_status ? status.fault : 0U));
    (void)logger_write(line);
    (void)snprintf(line, sizeof(line), ">ctrl_protection_count:%u\r\n",
                   (unsigned)(has_status ? status.protection_trip_count : 0U));
    (void)logger_write(line);
    (void)snprintf(line, sizeof(line), ">ctrl_protection_fault:%u\r\n",
                   (unsigned)(has_status ? status.last_protection_fault : 0U));
    (void)logger_write(line);
    (void)snprintf(line, sizeof(line), ">ctrl_protection_lockout:%u\r\n",
                   (unsigned)(has_status ? status.protection_lockout : 0U));
    (void)logger_write(line);
    (void)snprintf(line, sizeof(line), ">ctrl_recovery_ms:%lu\r\n",
                   (unsigned long)(has_status ? status.recovery_remaining_ms : 0U));
    (void)logger_write(line);
    if (blc != NULL) {
        for (uint8_t index = 0u; index < BLC_CONTROL_CELL_COUNT; index++) {
            (void)snprintf(line, sizeof(line), ">cell_%u_mv:%u\r\n",
                           (unsigned)(index + 1u),
                           (unsigned)((blc->cell_valid_mask &
                                       (uint8_t)(1u << index))
                                          ? blc->cell_voltage_mv[index] : 0u));
            (void)logger_write(line);
        }
        (void)snprintf(line, sizeof(line), ">cell_valid_mask:%u\r\n",
                       (unsigned)blc->cell_valid_mask);
        (void)logger_write(line);
        (void)snprintf(line, sizeof(line), ">cell_min_mv:%u\r\n",
                       (unsigned)((blc->cell_valid_mask == 0xFFu)
                                      ? blc->cell_voltage_mv[blc->target_index]
                                      : 0u));
        (void)logger_write(line);
        (void)snprintf(line, sizeof(line), ">cell_max_mv:%u\r\n",
                       (unsigned)((blc->cell_valid_mask == 0xFFu)
                                      ? blc->cell_voltage_mv[blc->max_index]
                                      : 0u));
        (void)logger_write(line);
        (void)snprintf(line, sizeof(line), ">cell_delta_raw:%u\r\n",
                       (unsigned)blc->delta_raw);
        (void)logger_write(line);
        (void)snprintf(line, sizeof(line), ">cell_delta_mv:%u\r\n",
                       (unsigned)g_bms.cell_voltage_diff_mv);
        (void)logger_write(line);
        (void)snprintf(line, sizeof(line), ">cell_target:%u\r\n",
                       (unsigned)(blc->target_index + 1u));
        (void)logger_write(line);
        (void)snprintf(line, sizeof(line), ">blc_state:%u\r\n",
                       (unsigned)blc->state);
        (void)logger_write(line);
        (void)snprintf(line, sizeof(line), ">blc_route_owner:%u\r\n",
                       (unsigned)(route != NULL ? BLC_GetOwner(route) : 0u));
        (void)logger_write(line);
        (void)snprintf(line, sizeof(line), ">blc_en:%u\r\n",
                       (unsigned)(route != NULL &&
                                  (BLC_GetLogicalOutput(route) &
                                   BLC_BIT_EN) != 0u));
        (void)logger_write(line);
        (void)snprintf(line, sizeof(line), ">blc_elapsed_ms:%lu\r\n",
                       (unsigned long)blc->balance_elapsed_ms);
        (void)logger_write(line);
        (void)snprintf(line, sizeof(line), ">blc_scan_count:%lu\r\n",
                       (unsigned long)blc->scan_count);
        (void)logger_write(line);
        (void)snprintf(line, sizeof(line), ">dcdc_state:%u\r\n",
                       (unsigned)(has_status ? status.state : 0u));
        (void)logger_write(line);
        (void)snprintf(line, sizeof(line), ">dcdc_fault:%u\r\n",
                       (unsigned)(has_status ? status.fault : 0u));
        (void)logger_write(line);
    }
    if (v4 != NULL) {
        (void)snprintf(line, sizeof(line), ">v4_active:%u\r\n",
                       (unsigned)(BLC_V4_GetState() != BLC_V4_IDLE));
        (void)logger_write(line);
        (void)snprintf(line, sizeof(line), ">v4_pulse_id:%lu\r\n",
                       (unsigned long)v4->pulse_id);
        (void)logger_write(line);
        (void)snprintf(line, sizeof(line), ">v4_target_cell:%u\r\n",
                       (unsigned)v4->target_cell);
        (void)logger_write(line);
        (void)snprintf(line, sizeof(line), ">v4_vref_before_mv:%ld\r\n",
                       (long)v4->vref_before_mv);
        (void)logger_write(line);
        (void)snprintf(line, sizeof(line), ">v4_vtarget_locked_mv:%ld\r\n",
                       (long)v4->vtarget_locked_mv);
        (void)logger_write(line);
        (void)snprintf(line, sizeof(line), ">v4_vcell_before_mv:%ld\r\n",
                       (long)v4->vcell_before_mv);
        (void)logger_write(line);
        (void)snprintf(line, sizeof(line), ">v4_vcell_after_mv:%ld\r\n",
                       (long)v4->vcell_after_mv);
        (void)logger_write(line);
        (void)snprintf(line, sizeof(line), ">v4_error_before_mv:%ld\r\n",
                       (long)v4->error_before_mv);
        (void)logger_write(line);
        (void)snprintf(line, sizeof(line), ">v4_error_after_mv:%ld\r\n",
                       (long)v4->error_after_mv);
        (void)logger_write(line);
        (void)snprintf(line, sizeof(line), ">v4_improvement_mv:%ld\r\n",
                       (long)v4->improvement_mv);
        (void)logger_write(line);
        (void)snprintf(line, sizeof(line), ">v4_q_mA_us:%lld\r\n",
                       (long long)v4->charge.q_mA_us);
        (void)logger_write(line);
        (void)snprintf(line, sizeof(line), ">v4_q_as_x1000:%lld\r\n",
                       (long long)(v4->charge.q_mA_us / 1000000LL));
        (void)logger_write(line);
        (void)snprintf(line, sizeof(line), ">v4_current_avg_ma:%ld\r\n",
                       (long)v4->charge.current_avg_ma);
        (void)logger_write(line);
        (void)snprintf(line, sizeof(line), ">v4_current_min_ma:%ld\r\n",
                       (long)v4->charge.current_min_ma);
        (void)logger_write(line);
        (void)snprintf(line, sizeof(line), ">v4_current_max_ma:%ld\r\n",
                       (long)v4->charge.current_max_ma);
        (void)logger_write(line);
        (void)snprintf(line, sizeof(line), ">v4_delta_vref_mv:%ld\r\n",
                       (long)v4->delta_vref_mv);
        (void)logger_write(line);
        (void)snprintf(line, sizeof(line), ">v4_response_valid:%u\r\n",
                       (unsigned)v4->response_valid);
        (void)logger_write(line);
        (void)snprintf(line, sizeof(line), ">v4_learning_flags:%lu\r\n",
                       (unsigned long)v4->learning_flags);
        (void)logger_write(line);
        (void)snprintf(line, sizeof(line), ">v4_scan_generation:%lu\r\n",
                       (unsigned long)(blc != NULL ? blc->scan_generation : 0u));
        (void)logger_write(line);
    }
    if (v41 != NULL) {
        (void)snprintf(line, sizeof(line), ">v41_active:%u\r\n",
                       (unsigned)v41->initialized);
        (void)logger_write(line);
        (void)snprintf(line, sizeof(line), ">v41_valid_count:%lu\r\n",
                       (unsigned long)v41->valid_count);
        (void)logger_write(line);
        (void)snprintf(line, sizeof(line), ">v41_rejected_count:%lu\r\n",
                       (unsigned long)v41->rejected_count);
        (void)logger_write(line);
        (void)snprintf(line, sizeof(line), ">v41_q_ema_mA_us:%lld\r\n",
                       (long long)v41->q_ema_mA_us);
        (void)logger_write(line);
        (void)snprintf(line, sizeof(line), ">v41_improvement_ema_mv:%ld\r\n",
                       (long)v41->improvement_ema_mv);
        (void)logger_write(line);
        (void)snprintf(line, sizeof(line), ">v41_response_ema_x1e9:%lld\r\n",
                       (long long)v41->response_ema_x1e9);
        (void)logger_write(line);
        (void)snprintf(line, sizeof(line), ">v41_response_min_x1e9:%ld\r\n",
                       (long)v41->response_min_x1e9);
        (void)logger_write(line);
        (void)snprintf(line, sizeof(line), ">v41_response_max_x1e9:%ld\r\n",
                       (long)v41->response_max_x1e9);
        (void)logger_write(line);
        (void)snprintf(line, sizeof(line), ">v41_quality_valid:%u\r\n",
                       (unsigned)v41->quality_valid);
        (void)logger_write(line);
        (void)snprintf(line, sizeof(line), ">v41_last_pulse_id:%lu\r\n",
                       (unsigned long)v41->last_pulse_id);
        (void)logger_write(line);
        (void)snprintf(line, sizeof(line), ">v41_last_learning_flags:%lu\r\n",
                       (unsigned long)v41->last_learning_flags);
        (void)logger_write(line);
    }
}

static void process_dcdc_trace(char *command, char *cursor)
{
    uint32_t rate_hz = DCDC_TRACE_DEFAULT_RATE_HZ;
    char *value = command;
    char *extra;

    if (value == NULL) {
        LOGW("DCDC", "invalid TRACE command\r\n");
        return;
    }
    if (strcmp(value, "OFF") == 0) {
        if (next_token(&cursor) != NULL) {
            LOGW("DCDC", "invalid TRACE OFF arguments\r\n");
            return;
        }
        s_trace_enabled = false;
        LOGI("DCDC", "trace OFF\r\n");
        return;
    }
    if (strcmp(value, "STATUS") == 0) {
        if (next_token(&cursor) != NULL) {
            LOGW("DCDC", "invalid TRACE STATUS arguments\r\n");
            return;
        }
        LOGI("DCDC", "trace %s rate=%luHz\r\n",
             s_trace_enabled ? "ON" : "OFF",
             (unsigned long)s_trace_rate_hz);
        return;
    }
    if (strcmp(value, "ON") != 0) {
        LOGW("DCDC", "invalid TRACE command\r\n");
        return;
    }

    extra = next_token(&cursor);
    if (extra != NULL &&
        (!parse_uint32(extra, &rate_hz) || next_token(&cursor) != NULL)) {
        LOGW("DCDC", "invalid TRACE ON rate\r\n");
        return;
    }
    if (rate_hz < DCDC_TRACE_MIN_RATE_HZ ||
        rate_hz > DCDC_TRACE_MAX_RATE_HZ) {
        LOGW("DCDC", "TRACE rate out of range=%luHz\r\n",
             (unsigned long)rate_hz);
        return;
    }

    s_trace_rate_hz = rate_hz;
    s_last_trace_ms = HAL_GetTick();
    s_trace_enabled = true;
    LOGI("DCDC", "trace ON rate=%luHz\r\n", (unsigned long)rate_hz);
}

static void print_dcdc_status(void)
{
    DCDC_PowerStatus_t status;
    DCDC_CurrentSample_t current_sample;
    DCDC_VoltageSample_t voltage_sample;
    DCDC_AdcDiagnostics_t adc_diagnostics;
    const bool has_current = dcdc_current_get_sample(&current_sample);
    const bool has_voltage = dcdc_voltage_get_sample(&voltage_sample);
    if (DCDC_PowerGetStatus(&status)) {
        LOGI("DCDC", "status state=%u(%s) mode=%u(%s) fault=%u(%s) duty=%u "
             "iref=%ld ilim=%ld protection=%u/%u last=%u lockout=%u "
             "recovery_ms=%lu\r\n",
             (unsigned)status.state,
             DCDC_StateToString(status.state),
             (unsigned)status.mode,
             DCDC_ModeToString(status.mode),
             (unsigned)status.fault,
             DCDC_FaultToString(status.fault),
             (unsigned)status.duty_permille,
             (long)status.current_reference_ma,
             (long)status.current_reference_limit_ma,
             (unsigned)status.protection_trip_count,
             (unsigned)DCDC_PROTECTION_MAX_CONSECUTIVE_TRIPS,
             (unsigned)status.last_protection_fault,
             (unsigned)status.protection_lockout,
             (unsigned long)status.recovery_remaining_ms);
        LOGI("DCDC", "voltage valid=%u raw=%u mv=%lu seq=%lu age_ms=%lu\r\n",
             (unsigned)has_voltage,
             has_voltage ? (unsigned)voltage_sample.raw : 0U,
             has_voltage ? (unsigned long)voltage_sample.voltage_mv : 0UL,
             has_voltage ? (unsigned long)voltage_sample.sequence : 0UL,
                 has_voltage ? (unsigned long)
                 ((HAL_GetTick() * 1000UL -
                   voltage_sample.timestamp_us) / 1000UL) : 0UL);
        LOGI("DCDC", "current valid=%u raw=%d ma=%ld seq=%lu age_ms=%lu\r\n",
             (unsigned)has_current,
             has_current ? (int)current_sample.raw : 0,
             has_current ? (long)current_sample.current_ma : 0L,
             has_current ? (unsigned long)current_sample.sequence : 0UL,
             has_current ? (unsigned long)
                 ((HAL_GetTick() * 1000UL -
                 current_sample.timestamp_us) / 1000UL) : 0UL);
        if (dcdc_voltage_get_diagnostics(&adc_diagnostics)) {
            const uint32_t diag_now_ms = HAL_GetTick();
            const uint32_t diag_elapsed_ms = diag_now_ms - s_last_diag_ms;
            const uint32_t adc_rate = (diag_elapsed_ms == 0U ||
                adc_diagnostics.callback_count < s_last_diag_adc_count) ? 0U :
                ((adc_diagnostics.callback_count - s_last_diag_adc_count) *
                 1000UL) / diag_elapsed_ms;
            const uint32_t cc_rate = (diag_elapsed_ms == 0U ||
                adc_diagnostics.current_tick_count < s_last_diag_cc_count) ? 0U :
                ((adc_diagnostics.current_tick_count - s_last_diag_cc_count) *
                 1000UL) / diag_elapsed_ms;
            const uint32_t cv_rate = (diag_elapsed_ms == 0U ||
                adc_diagnostics.voltage_tick_count < s_last_diag_cv_count) ? 0U :
                ((adc_diagnostics.voltage_tick_count - s_last_diag_cv_count) *
                 1000UL) / diag_elapsed_ms;
            LOGI("DCDC", "control cc=%lu cv=%lu "
                 "rate=%lu/%lu/%luHz target=%lu/%lu/%luHz\r\n",
                 (unsigned long)adc_diagnostics.current_tick_count,
                 (unsigned long)adc_diagnostics.voltage_tick_count,
                 (unsigned long)adc_rate,
                 (unsigned long)cc_rate,
                 (unsigned long)cv_rate,
                 (unsigned long)DCDC_ADC_SAMPLE_FREQUENCY_HZ,
                 (unsigned long)DCDC_CONTROL_LOOP_FREQUENCY_HZ,
                 (unsigned long)DCDC_VOLTAGE_LOOP_FREQUENCY_HZ);
            s_last_diag_ms = diag_now_ms;
            s_last_diag_adc_count = adc_diagnostics.callback_count;
            s_last_diag_cc_count = adc_diagnostics.current_tick_count;
            s_last_diag_cv_count = adc_diagnostics.voltage_tick_count;
        }
    }
}

static void process_dcdc_command(char *line)
{
    char *cursor = line;
    char *root = next_token(&cursor);
    char *name;
    char *value;
    char *trace_command;

    if (root == NULL || strcmp(root, "DCDC") != 0) {
        LOGW("UART", "invalid command\r\n");
        return;
    }
    name = next_token(&cursor);
    if (BLC_Control_GetState()->balance_active && name != NULL &&
        (strcmp(name, "SETUP") == 0 || strcmp(name, "CAL") == 0 ||
         strcmp(name, "OPEN_START") == 0 || strcmp(name, "MODE") == 0 ||
         strcmp(name, "DEFAULT") == 0)) {
        LOGW("DCDC", "command rejected: BLC balance owns power stage\r\n");
        return;
    }
    if (name != NULL && strcmp(name, "SETUP") == 0) {
        process_dcdc_setup(cursor);
        return;
    }
    if (name != NULL && strcmp(name, "CAL") == 0) {
        process_dcdc_calibration(cursor);
        return;
    }
    if (name != NULL && strcmp(name, "OPEN_START") == 0) {
        process_dcdc_open_start(cursor);
        return;
    }
    if (name != NULL && strcmp(name, "TRACE") == 0) {
        trace_command = next_token(&cursor);
        process_dcdc_trace(trace_command, cursor);
        return;
    }
    value = next_token(&cursor);
    if (name == NULL) {
        LOGW("DCDC", "invalid command\r\n");
        return;
    }

    if (strcmp(name, "START") == 0 && value == NULL) {
        if (BLC_Control_GetState()->balance_active) {
            LOGW("DCDC", "START rejected: BLC balance owns power stage\r\n");
        } else {
            LOGI("DCDC", "start %s\r\n",
                 DCDC_PowerRequestStart() ? "accepted" : "rejected");
        }
    } else if (strcmp(name, "STOP") == 0 && value == NULL) {
        if (BLC_Control_GetState()->balance_active) {
            LOGI("DCDC", "stop delegated to BLC balance %s\r\n",
                 BLC_Control_RequestBalanceStop() ? "accepted" : "rejected");
        } else {
            LOGI("DCDC", "stop %s\r\n",
                 DCDC_PowerRequestStop() ? "accepted" : "rejected");
        }
    } else if (strcmp(name, "DEFAULT") == 0 && value == NULL) {
        DCDC_RuntimeConfig_t config;
        DCDC_ConfigReset(&config);
        LOGI("DCDC", "default %s\r\n",
             DCDC_PowerSetConfig(&config) ? "accepted" : "rejected");
    } else if (strcmp(name, "HELP") == 0 && value == NULL) {
        LOGI("DCDC", "SETUP CC <VSET> <IMAX> <ISET> <OVP> <OCP> "
             "<KP_I> <KI_I>; SETUP CC_CV <VSET> <IMAX> <OVP> <OCP> "
             "<KP_I> <KI_I> <KP_V> <KI_V>; "
             "OPEN_START <DUTY_PERMILLE> <OVP_MV> <OCP_MA>; "
             "CAL CURRENT <OFFSET_RAW> <GAIN_NUM> <GAIN_DEN>; "
             "START/STOP/STATUS/TRACE ON [HZ]/TRACE OFF/TRACE STATUS/DEFAULT\r\n");
    } else if (strcmp(name, "STATUS") == 0) {
        if (value != NULL) {
            if (strcmp(value, "0") == 0 || strcmp(value, "OFF") == 0) {
                s_periodic_status_enabled = false;
                LOGI("DCDC", "periodic status OFF\r\n");
            } else {
                s_periodic_status_enabled = true;
                s_last_status_ms = HAL_GetTick();
                LOGI("DCDC", "periodic status ON (1s)\r\n");
                print_dcdc_status();
            }
        } else {
            s_periodic_status_enabled = !s_periodic_status_enabled;
            s_last_status_ms = HAL_GetTick();
            LOGI("DCDC", "periodic status %s\r\n",
                 s_periodic_status_enabled ? "ON (1s)" : "OFF");
            print_dcdc_status();
        }
    } else if (strcmp(name, "MODE") == 0 && value != NULL &&
               next_token(&cursor) == NULL) {
        bool accepted = false;
        if (strcmp(value, "OPEN") == 0) {
            accepted = DCDC_PowerSetMode(DCDC_MODE_OPEN_LOOP);
        } else if (strcmp(value, "CC") == 0) {
            accepted = DCDC_PowerSetMode(DCDC_MODE_CC);
        } else if (strcmp(value, "CC_CV") == 0) {
            accepted = DCDC_PowerSetMode(DCDC_MODE_CC_CV);
        }
        LOGI("DCDC", "mode %s %s\r\n", value,
             accepted ? "accepted" : "rejected");
    } else if (value != NULL && next_token(&cursor) == NULL) {
        (void)update_dcdc_config(name, value);
    } else {
        LOGW("DCDC", "invalid command\r\n");
    }
}

static void process_power_command(char *line)
{
    char *cursor = line;
    char *name = next_token(&cursor);
    char *value = next_token(&cursor);
    uint32_t parsed;
    bool enable;

    if (name == NULL || value == NULL || next_token(&cursor) != NULL ||
        !parse_uint32(value, &parsed) || (parsed > 1U)) {
        LOGW("UART", "invalid power command\r\n");
        return;
    }
    enable = parsed != 0U;
    if (strcmp(name, "EN") == 0) {
        LOGI("BLC", "UART EN %u %s\r\n", (unsigned)enable,
             BLC_Control_RequestEnable(enable) ? "accepted" : "rejected");
    } else if (strcmp(name, "PWM") == 0) {
        LOGI("BLC", "UART PWM %u %s\r\n", (unsigned)enable,
             BLC_Control_RequestPwm(enable) ? "accepted" : "rejected");
    } else {
        LOGW("UART", "invalid power command\r\n");
    }
}

static void process_dwin_command(char *line)
{
    char *cursor = line;
    char *root = next_token(&cursor);
    char *command = next_token(&cursor);

    if (root == NULL || command == NULL || strcmp(root, "DWIN") != 0) {
        LOGW("DWIN", "invalid command\r\n");
        return;
    }
    if (strcmp(command, "RESET") == 0 && next_token(&cursor) == NULL) {
        LOGI("DWIN", "soft reset %s\r\n",
             DWIN_RequestSoftReset() ? "accepted" : "rejected");
        return;
    }
    if (strcmp(command, "HELP") == 0 && next_token(&cursor) == NULL) {
        LOGI("DWIN", "RESET\r\n");
        return;
    }
    LOGW("DWIN", "invalid command\r\n");
}

static void finish_command(void)
{
    if (s_command_length == 0U) {
        return;
    }
    s_command[s_command_length] = '\0';
    uppercase_command();
    if (strncmp((char *)s_command, "DWIN", 4U) == 0) {
        process_dwin_command((char *)s_command);
    } else if (strncmp((char *)s_command, "DCDC", 4U) == 0) {
        process_dcdc_command((char *)s_command);
    } else if (strncmp((char *)s_command, "BLC", 3U) == 0) {
        process_blc_command((char *)s_command);
    } else {
        process_power_command((char *)s_command);
    }
    s_command_length = 0U;
}

static void finish_legacy_power_command_if_complete(void)
{
    if (s_command_length == 4U &&
        ((memcmp(s_command, "EN ", 3U) == 0) ||
         (memcmp(s_command, "PWM ", 4U) == 0))) {
        /* PWM commands are five bytes including the digit; the condition is
         * handled below. */
        if (memcmp(s_command, "EN ", 3U) == 0 &&
            (s_command[3] == (uint8_t)'0' ||
             s_command[3] == (uint8_t)'1')) {
            finish_command();
        }
    } else if (s_command_length == 5U &&
               memcmp(s_command, "PWM ", 4U) == 0 &&
               (s_command[4] == (uint8_t)'0' ||
                s_command[4] == (uint8_t)'1')) {
        finish_command();
    }
}

void BLC_UartControl_Process(void)
{
    const uint32_t now_ms = HAL_GetTick();
    if (s_periodic_status_enabled &&
        (uint32_t)(now_ms - s_last_status_ms) >= 1000U) {
        s_last_status_ms = now_ms;
        print_dcdc_status();
    }
    if (s_trace_enabled && s_trace_rate_hz != 0U &&
        (uint32_t)(now_ms - s_last_trace_ms) >=
        (1000U / s_trace_rate_hz)) {
        s_last_trace_ms = now_ms;
        print_dcdc_trace_sample();
    }

    uint8_t buffer[16];
    const uint16_t count = usart3_rx(buffer, sizeof(buffer));

    for (uint16_t index = 0U; index < count; index++) {
        const uint8_t byte = buffer[index];

        if ((byte == (uint8_t)'\r') || (byte == (uint8_t)'\n')) {
            finish_command();
            continue;
        }
        if (s_command_length == 0U &&
            byte >= (uint8_t)'0' && byte <= (uint8_t)'8') {
            process_single_byte(byte);
            continue;
        }
        if (s_command_length == 0U && is_space(byte)) {
            continue;
        }
        if (s_command_length >= UART_COMMAND_MAX_LENGTH - 1U) {
            LOGW("UART", "command too long\r\n");
            s_command_length = 0U;
            continue;
        }
        s_command[s_command_length++] = byte;
        finish_legacy_power_command_if_complete();
    }
}
