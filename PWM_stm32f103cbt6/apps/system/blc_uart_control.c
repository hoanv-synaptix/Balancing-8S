#include "blc_uart_control.h"

#include "blc_control.h"
#include "dcdc_current.h"
#include "dcdc_power.h"
#include "dcdc_voltage.h"
#include "logger.h"
#include "usart.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define UART_COMMAND_MAX_LENGTH 64U
#define DCDC_SETUP_CC_VALUE_COUNT 7U
#define DCDC_SETUP_CC_CV_VALUE_COUNT 9U
#define DCDC_SETUP_VALUE_CAPACITY 9U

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
        config.open_loop_duty_permille = (uint16_t)parsed;
    } else if (strcmp(name, "IREF_MA") == 0) {
        config.current_setpoint_ma = (int32_t)parsed;
    } else if (strcmp(name, "VREF_MV") == 0) {
        config.voltage_setpoint_mv = (int32_t)parsed;
    } else if (strcmp(name, "ILIMIT_MA") == 0) {
        config.current_limit_ma = (int32_t)parsed;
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
        value_count++;
    }

    if (next_token(&cursor) != NULL ||
        value_count != (cc_cv ? DCDC_SETUP_CC_CV_VALUE_COUNT
                              : DCDC_SETUP_CC_VALUE_COUNT) ||
        !DCDC_PowerGetConfig(&config)) {
        LOGW("DCDC", "invalid SETUP argument count\r\n");
        return;
    }

    /* Common setup order:
     * VREF_MV ILIMIT_MA IREF_MA OVP_MV OCP_MA KP_I KI_I
     * CC_CV additionally carries KP_V KI_V. */
    config.voltage_setpoint_mv = (int32_t)value[0];
    config.current_limit_ma = (int32_t)value[1];
    config.current_setpoint_ma = (int32_t)value[2];
    config.overvoltage_limit_mv = (int32_t)value[3];
    config.overcurrent_limit_ma = (int32_t)value[4];
    config.current_kp = (int32_t)value[5];
    config.current_ki = (int32_t)value[6];
    config.voltage_kp = cc_cv ? (int32_t)value[7] : 0;
    config.voltage_ki = cc_cv ? (int32_t)value[8] : 0;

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
        !parse_uint32(gain_den_text, &gain_den) || gain_den == 0U) {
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

static void process_dcdc_command(char *line)
{
    char *cursor = line;
    char *root = next_token(&cursor);
    char *name;
    char *value;

    if (root == NULL || strcmp(root, "DCDC") != 0) {
        LOGW("UART", "invalid command\r\n");
        return;
    }
    name = next_token(&cursor);
    if (name != NULL && strcmp(name, "SETUP") == 0) {
        process_dcdc_setup(cursor);
        return;
    }
    if (name != NULL && strcmp(name, "CAL") == 0) {
        process_dcdc_calibration(cursor);
        return;
    }
    value = next_token(&cursor);
    if (name == NULL) {
        LOGW("DCDC", "invalid command\r\n");
        return;
    }

    if (strcmp(name, "START") == 0 && value == NULL) {
        LOGI("DCDC", "start %s\r\n",
             DCDC_PowerRequestStart() ? "accepted" : "rejected");
    } else if (strcmp(name, "STOP") == 0 && value == NULL) {
        LOGI("DCDC", "stop %s\r\n",
             DCDC_PowerRequestStop() ? "accepted" : "rejected");
    } else if (strcmp(name, "DEFAULT") == 0 && value == NULL) {
        DCDC_RuntimeConfig_t config;
        DCDC_ConfigReset(&config);
        LOGI("DCDC", "default %s\r\n",
             DCDC_PowerSetConfig(&config) ? "accepted" : "rejected");
    } else if (strcmp(name, "HELP") == 0 && value == NULL) {
        LOGI("DCDC", "SETUP CC <VREF> <ILIM> <IREF> <OVP> <OCP> "
             "<KP_I> <KI_I>; SETUP CC_CV ... <KP_V> <KI_V>; "
             "CAL CURRENT <OFFSET_RAW> <GAIN_NUM> <GAIN_DEN>; "
             "START/STOP/STATUS/DEFAULT\r\n");
    } else if (strcmp(name, "STATUS") == 0 && value == NULL) {
        DCDC_PowerStatus_t status;
        DCDC_CurrentSample_t current_sample;
        DCDC_VoltageSample_t voltage_sample;
        const bool has_current = dcdc_current_get_sample(&current_sample);
        const bool has_voltage = dcdc_voltage_get_sample(&voltage_sample);
        if (DCDC_PowerGetStatus(&status)) {
            LOGI("DCDC", "status state=%u mode=%u fault=%u duty=%u "
                 "iref=%ld\r\n",
                 (unsigned)status.state,
                 (unsigned)status.mode,
                 (unsigned)status.fault,
                 (unsigned)status.duty_permille,
                 (long)status.current_reference_ma);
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

static void finish_command(void)
{
    if (s_command_length == 0U) {
        return;
    }
    s_command[s_command_length] = '\0';
    uppercase_command();
    if (strncmp((char *)s_command, "DCDC", 4U) == 0) {
        process_dcdc_command((char *)s_command);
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
