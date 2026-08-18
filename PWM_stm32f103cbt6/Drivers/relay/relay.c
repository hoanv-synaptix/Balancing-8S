#include "relay.h"

#include "main.h"

static bool s_load_enabled;

void Relay_Init(void)
{
    HAL_GPIO_WritePin(RELAY_IO_GPIO_Port, RELAY_IO_Pin,
                      RELAY_LOAD_DISCONNECTED_LEVEL);
    s_load_enabled = false;
}

void Relay_SetLoadEnabled(bool enabled)
{
    HAL_GPIO_WritePin(RELAY_IO_GPIO_Port, RELAY_IO_Pin,
                      enabled ? RELAY_LOAD_CONNECTED_LEVEL :
                                RELAY_LOAD_DISCONNECTED_LEVEL);
    s_load_enabled = enabled;
}

void Relay_DisconnectForCellOvertemperature(void)
{
    Relay_SetLoadEnabled(false);
}

bool Relay_IsLoadEnabled(void)
{
    return s_load_enabled;
}
