#include "blc_uart_control.h"

#include "blc_control.h"
#include "logger.h"
#include "usart.h"

#include <stdbool.h>
#include <stdint.h>

#define BLC_UART_COMMAND_MAX 15u

static uint8_t s_command[BLC_UART_COMMAND_MAX];
static uint8_t s_command_length;

static bool is_space(uint8_t byte)
{
    return (byte == (uint8_t)' ') || (byte == (uint8_t)'\t');
}

typedef enum
{
    POWER_PARSE_PARTIAL = 0,
    POWER_PARSE_COMPLETE,
    POWER_PARSE_INVALID
} power_parse_status_t;

static power_parse_status_t parse_power_command(bool *is_en, bool *enable)
{
    uint8_t i = 0u;
    uint8_t name_length = 0u;
    const uint8_t *name = NULL;
    static const uint8_t en_name[] = {'E', 'N'};
    static const uint8_t pwm_name[] = {'P', 'W', 'M'};

    while ((i < s_command_length) && is_space(s_command[i])) {
        i++;
    }

    if (i >= s_command_length) {
        return POWER_PARSE_PARTIAL;
    }

    if (s_command[i] == (uint8_t)'E') {
        *is_en = true;
        name = en_name;
        name_length = 2u;
    } else if (s_command[i] == (uint8_t)'P') {
        *is_en = false;
        name = pwm_name;
        name_length = 3u;
    } else {
        return POWER_PARSE_INVALID;
    }

    for (uint8_t j = 0u; j < name_length; j++) {
        if ((uint8_t)(i + j) >= s_command_length) {
            return POWER_PARSE_PARTIAL;
        }
        if (s_command[i + j] != name[j]) {
            return POWER_PARSE_INVALID;
        }
    }

    i = (uint8_t)(i + name_length);
    while ((i < s_command_length) && is_space(s_command[i])) {
        i++;
    }
    if (i >= s_command_length) {
        return POWER_PARSE_PARTIAL;
    }
    if ((s_command[i] != (uint8_t)'0') &&
        (s_command[i] != (uint8_t)'1')) {
        return POWER_PARSE_INVALID;
    }

    *enable = (s_command[i] == (uint8_t)'1');
    i++;
    while ((i < s_command_length) && is_space(s_command[i])) {
        i++;
    }
    return (i == s_command_length) ? POWER_PARSE_COMPLETE
                                    : POWER_PARSE_INVALID;
}

static void process_power_command(void)
{
    bool is_en;
    bool enable;

    if (parse_power_command(&is_en, &enable) != POWER_PARSE_COMPLETE) {
        return;
    }

    if (is_en) {
        if (BLC_Control_RequestEnable(enable)) {
            LOGI("BLC", "UART EN %u accepted\r\n", (unsigned)enable);
        } else {
            LOGW("BLC", "UART EN %u rejected state=%u\r\n",
                 (unsigned)enable,
                 (unsigned)BLC_Control_GetState()->state);
        }
    } else {
        if (BLC_Control_RequestPwm(enable)) {
            LOGI("BLC", "UART PWM %u accepted\r\n", (unsigned)enable);
        } else {
            LOGW("BLC", "UART PWM %u rejected state=%u\r\n",
                 (unsigned)enable,
                 (unsigned)BLC_Control_GetState()->state);
        }
    }
}

static power_parse_status_t power_command_status(void)
{
    bool is_en;
    bool enable;

    return parse_power_command(&is_en, &enable);
}

static void finish_command(void)
{
    if (s_command_length != 0u) {
        if (power_command_status() == POWER_PARSE_COMPLETE) {
            process_power_command();
        } else {
            LOGW("BLC", "UART invalid command\r\n");
        }
        s_command_length = 0u;
    }
}

static void process_single_byte(uint8_t byte)
{
    uint8_t channel;

    if ((byte >= (uint8_t)'1') && (byte <= (uint8_t)'8')) {
        channel = (uint8_t)(byte - (uint8_t)'0');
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
            LOGW("BLC", "UART stop rejected\r\n");
        }
    }
}

void BLC_UartControl_Process(void)
{
    uint8_t buffer[16];
    const uint16_t count = usart3_rx(buffer, sizeof(buffer));

    for (uint16_t i = 0u; i < count; i++) {
        uint8_t byte = buffer[i];

        if ((byte >= (uint8_t)'a') && (byte <= (uint8_t)'z')) {
            byte = (uint8_t)(byte - ((uint8_t)'a' - (uint8_t)'A'));
        }

        if ((byte == (uint8_t)'\r') || (byte == (uint8_t)'\n')) {
            finish_command();
            continue;
        }

        if ((s_command_length == 0u) &&
            (((byte >= (uint8_t)'0') && (byte <= (uint8_t)'8')))) {
            /* Preserve the existing one-byte channel/stop protocol. */
            process_single_byte(byte);
            continue;
        }

        if ((s_command_length == 0u) && is_space(byte)) {
            continue;
        }

        if (s_command_length < BLC_UART_COMMAND_MAX) {
            s_command[s_command_length++] = byte;
            /* EN/PWM commands are accepted with or without CR/LF. */
            const power_parse_status_t status = power_command_status();
            if (status == POWER_PARSE_COMPLETE) {
                finish_command();
            } else if (status == POWER_PARSE_INVALID) {
                LOGW("BLC", "UART invalid command\r\n");
                s_command_length = 0u;
            }
        } else {
            LOGW("BLC", "UART command too long\r\n");
            s_command_length = 0u;
        }
    }
}
