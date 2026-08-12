#ifndef HC595_H
#define HC595_H

#include "stm32f1xx_hal.h"
#include <stdbool.h>
#include <stdint.h>

typedef struct HC595_HandleTypeDef
{
    SPI_HandleTypeDef *hspi;
    GPIO_TypeDef *latch_port;
    uint16_t latch_pin;
    GPIO_TypeDef *noe_port;
    uint16_t noe_pin;
    GPIO_TypeDef *nmr_port;
    uint16_t nmr_pin;
    bool active_low;
    bool swap_bytes;
    const uint8_t *logical_to_physical_map;
    uint16_t last_logical_value;
    uint16_t last_physical_value;
    HAL_StatusTypeDef last_hal_status;
    uint8_t dma_bytes[2];
    uint16_t pending_physical_value;
    bool dma_busy;
    void (*tx_complete_callback)(struct HC595_HandleTypeDef *dev);
} HC595_HandleTypeDef;

HAL_StatusTypeDef HC595_Init(HC595_HandleTypeDef *dev);
void HC595_SetOutputEnable(HC595_HandleTypeDef *dev, bool enable);
HAL_StatusTypeDef HC595_WriteLogical16(HC595_HandleTypeDef *dev,
                                       uint16_t logical_value);
HAL_StatusTypeDef HC595_WritePhysical16(HC595_HandleTypeDef *dev,
                                         uint16_t physical_value);
HAL_StatusTypeDef HC595_StartWritePhysical16Async(HC595_HandleTypeDef *dev,
                                                  uint16_t physical_value);
bool HC595_IsBusy(const HC595_HandleTypeDef *dev);
void HC595_OnTxComplete(HC595_HandleTypeDef *dev);
void HC595_AbortAsync(HC595_HandleTypeDef *dev);
uint16_t HC595_MapLogicalToPhysical(const HC595_HandleTypeDef *dev,
                                    uint16_t logical_value);
void HC595_ForceSafe(HC595_HandleTypeDef *dev);

#endif /* HC595_H */
