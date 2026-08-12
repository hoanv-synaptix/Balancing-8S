#include "blc_hc595_adapter.h"

uint16_t BLC_HC595_MapLogicalToPhysical(uint16_t logical_value)
{
    uint16_t physical = 0u;

    if ((logical_value & BLC_BIT_CELL0) != 0u) {
        physical |= HC595_U800_Q0;
    }
    if ((logical_value & BLC_BIT_CELL1) != 0u) {
        physical |= HC595_U800_Q1;
    }
    if ((logical_value & BLC_BIT_CELL2) != 0u) {
        physical |= HC595_U800_Q2;
    }
    if ((logical_value & BLC_BIT_CELL3) != 0u) {
        physical |= HC595_U800_Q3;
    }
    if ((logical_value & BLC_BIT_CELL4) != 0u) {
        physical |= HC595_U800_Q4;
    }
    if ((logical_value & BLC_BIT_CELL5) != 0u) {
        physical |= HC595_U800_Q5;
    }
    if ((logical_value & BLC_BIT_CELL6) != 0u) {
        physical |= HC595_U800_Q6;
    }
    if ((logical_value & BLC_BIT_CELL7) != 0u) {
        physical |= HC595_U800_Q7;
    }
    if ((logical_value & BLC_BIT_CELL8) != 0u) {
        physical |= HC595_U801_Q0;
    }
    if ((logical_value & BLC_BIT_CELL_L_EVEN) != 0u) {
        physical |= HC595_U801_Q1;
    }
    if ((logical_value & BLC_BIT_CELL_L_ODD) != 0u) {
        physical |= HC595_U801_Q2;
    }
    if ((logical_value & BLC_BIT_CELL_H_EVEN) != 0u) {
        physical |= HC595_U801_Q3;
    }
    if ((logical_value & BLC_BIT_CELL_H_ODD) != 0u) {
        physical |= HC595_U801_Q4;
    }
    if ((logical_value & BLC_BIT_EN) != 0u) {
        physical |= HC595_U801_Q5;
    }

    return physical;
}

HAL_StatusTypeDef BLC_HC595_Init(BLC_HC595_HandleTypeDef *dev)
{
    if ((dev == NULL) || (dev->driver == NULL)) {
        return HAL_ERROR;
    }

    dev->last_logical_value = 0u;
    dev->last_physical_value = 0u;
    return HC595_Init(dev->driver);
}

void BLC_HC595_SetOutputEnable(BLC_HC595_HandleTypeDef *dev, bool enable)
{
    if ((dev != NULL) && (dev->driver != NULL)) {
        HC595_SetOutputEnable(dev->driver, enable);
    }
}

HAL_StatusTypeDef BLC_HC595_WriteLogical16(BLC_HC595_HandleTypeDef *dev,
                                           uint16_t logical_value)
{
    if ((dev == NULL) || (dev->driver == NULL)) {
        return HAL_ERROR;
    }

    const uint16_t physical_value =
        BLC_HC595_MapLogicalToPhysical(logical_value);
    const HAL_StatusTypeDef status =
        HC595_WritePhysical16(dev->driver, physical_value);
    if (status == HAL_OK) {
        dev->last_logical_value = logical_value;
        dev->last_physical_value = physical_value;
    }
    return status;
}

HAL_StatusTypeDef BLC_HC595_StartWriteLogical16Async(
    BLC_HC595_HandleTypeDef *dev, uint16_t logical_value)
{
    if ((dev == NULL) || (dev->driver == NULL)) {
        return HAL_ERROR;
    }

    const uint16_t physical_value =
        BLC_HC595_MapLogicalToPhysical(logical_value);
    const HAL_StatusTypeDef status =
        HC595_StartWritePhysical16Async(dev->driver, physical_value);
    if (status == HAL_OK) {
        dev->last_logical_value = logical_value;
        dev->last_physical_value = physical_value;
    }
    return status;
}

void BLC_HC595_ForceSafe(BLC_HC595_HandleTypeDef *dev)
{
    if (dev != NULL) {
        HC595_ForceSafe((dev->driver));
        dev->last_logical_value = 0u;
        dev->last_physical_value = 0u;
    }
}
