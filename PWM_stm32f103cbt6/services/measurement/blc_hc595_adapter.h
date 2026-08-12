#ifndef BLC_HC595_ADAPTER_H
#define BLC_HC595_ADAPTER_H

#include "blc_bits.h"
#include "hc595.h"
#include <stdint.h>

typedef struct
{
    HC595_HandleTypeDef *driver;
    uint16_t last_logical_value;
    uint16_t last_physical_value;
} BLC_HC595_HandleTypeDef;

/* Physical mask positions: low byte is U801, high byte is U800. */
#define HC595_U801_Q0             ((uint16_t)(1u << 0))
#define HC595_U801_Q1             ((uint16_t)(1u << 1))
#define HC595_U801_Q2             ((uint16_t)(1u << 2))
#define HC595_U801_Q3             ((uint16_t)(1u << 3))
#define HC595_U801_Q4             ((uint16_t)(1u << 4))
#define HC595_U801_Q5             ((uint16_t)(1u << 5))
#define HC595_U800_Q0             ((uint16_t)(1u << 8))
#define HC595_U800_Q1             ((uint16_t)(1u << 9))
#define HC595_U800_Q2             ((uint16_t)(1u << 10))
#define HC595_U800_Q3             ((uint16_t)(1u << 11))
#define HC595_U800_Q4             ((uint16_t)(1u << 12))
#define HC595_U800_Q5             ((uint16_t)(1u << 13))
#define HC595_U800_Q6             ((uint16_t)(1u << 14))
#define HC595_U800_Q7             ((uint16_t)(1u << 15))

HAL_StatusTypeDef BLC_HC595_Init(BLC_HC595_HandleTypeDef *dev);
void BLC_HC595_SetOutputEnable(BLC_HC595_HandleTypeDef *dev, bool enable);
HAL_StatusTypeDef BLC_HC595_WriteLogical16(BLC_HC595_HandleTypeDef *dev,
                                           uint16_t logical_value);
HAL_StatusTypeDef BLC_HC595_StartWriteLogical16Async(
    BLC_HC595_HandleTypeDef *dev, uint16_t logical_value);
void BLC_HC595_ForceSafe(BLC_HC595_HandleTypeDef *dev);
uint16_t BLC_HC595_MapLogicalToPhysical(uint16_t logical_value);

#endif /* BLC_HC595_ADAPTER_H */
