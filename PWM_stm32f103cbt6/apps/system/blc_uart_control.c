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
        uint8_t cell = 0u;

        if ((byte >= (uint8_t)'1') && (byte <= (uint8_t)'8')) {
            cell = (uint8_t)(byte - (uint8_t)'0');
        } else if ((byte >= 1u) && (byte <= 8u)) {
            cell = byte;
        } else {
            continue; /* ignore CR/LF, spaces and unsupported commands */
        }

        if (BLC_Control_RequestRouteTestCell(cell)) {
            LOGI("BLC", "UART request Cell%u\r\n", (unsigned)cell);
        } else {
            LOGW("BLC", "UART invalid cell=%u\r\n", (unsigned)cell);
        }
    }
}
