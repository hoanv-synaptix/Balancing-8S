#include "blc_uart_control.h"

#include "blc_control.h"
#include "logger.h"
#include "usart.h"

void BLC_UartControl_Process(void)
{
    uint8_t buffer[16];
    const uint16_t count = usart3_rx(buffer, sizeof(buffer));

    for (uint16_t i = 0u; i < count; i++) {
        const uint8_t byte = buffer[i];
        uint8_t channel = 0u;

        if ((byte >= (uint8_t)'1') && (byte <= (uint8_t)'8')) {
            channel = (uint8_t)(byte - (uint8_t)'0');
        } else if (byte == (uint8_t)'0') {
            if (BLC_Control_RequestMeasurementStop()) {
                LOGI("BLC", "UART measurement stop\r\n");
            } else {
                LOGW("BLC", "UART stop rejected\r\n");
            }
        } else {
            continue; /* ignore CR/LF, spaces and unsupported commands */
        }

        if (channel != 0u) {
            if (BLC_Control_RequestMeasurementCell(channel)) {
                LOGI("BLC", "UART measurement request channel=%u\r\n",
                     (unsigned)channel);
            } else {
                LOGW("BLC", "measurement busy active_channel=%u\r\n",
                     (unsigned)BLC_Control_GetState()->measurement_channel);
            }
        }
    }
}
