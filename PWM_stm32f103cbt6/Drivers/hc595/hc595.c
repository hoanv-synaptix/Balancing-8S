#include "hc595.h"

static uint16_t hc595_apply_bit_map(const HC595_HandleTypeDef *dev,
                                     uint16_t logical_value)
{
    uint16_t physical = 0u;

    if (dev->logical_to_physical_map == NULL) {
        return logical_value;
    }

    for (uint8_t logical_bit = 0u; logical_bit < 16u; logical_bit++) {
        const uint8_t physical_bit = dev->logical_to_physical_map[logical_bit];
        if ((physical_bit < 16u) &&
            ((logical_value & (uint16_t)(1u << logical_bit)) != 0u)) {
            physical |= (uint16_t)(1u << physical_bit);
        }
    }

    return physical;
}

static HC595_HandleTypeDef *s_dma_device;

uint16_t HC595_MapLogicalToPhysical(const HC595_HandleTypeDef *dev,
                                    uint16_t logical_value)
{
    uint16_t physical;

    if (dev == NULL) {
        return 0u;
    }

    physical = hc595_apply_bit_map(dev, logical_value);
    return dev->active_low ? (uint16_t)~physical : physical;
}

HAL_StatusTypeDef HC595_Init(HC595_HandleTypeDef *dev)
{
    if ((dev == NULL) || (dev->hspi == NULL) ||
        (dev->latch_port == NULL) || (dev->latch_pin == 0u)) {
        return HAL_ERROR;
    }

    if ((dev->noe_port != NULL) && (dev->noe_pin != 0u)) {
        HAL_GPIO_WritePin(dev->noe_port, dev->noe_pin, GPIO_PIN_SET);
    }
    if ((dev->nmr_port != NULL) && (dev->nmr_pin != 0u)) {
        HAL_GPIO_WritePin(dev->nmr_port, dev->nmr_pin, GPIO_PIN_SET);
    }

    HAL_GPIO_WritePin(dev->latch_port, dev->latch_pin, GPIO_PIN_RESET);
    dev->last_logical_value = 0u;
    dev->last_physical_value = 0u;
    dev->last_hal_status = HAL_OK;
    dev->dma_busy = false;
    dev->pending_physical_value = 0u;
    dev->tx_complete_callback = NULL;

    /* This is the generic physical driver: reset the shift register with a
     * physical zero mask. Functional polarity belongs to the board adapter. */
    if (HC595_WritePhysical16(dev, 0u) != HAL_OK) {
        HC595_ForceSafe(dev);
        return HAL_ERROR;
    }

    /* Keep outputs disabled until the route owner has completed the full
     * selector sequence and explicitly enables the output. */
    return HAL_OK;
}

void HC595_SetOutputEnable(HC595_HandleTypeDef *dev, bool enable)
{
    if ((dev != NULL) && (dev->noe_port != NULL) && (dev->noe_pin != 0u)) {
        HAL_GPIO_WritePin(dev->noe_port, dev->noe_pin,
                         enable ? GPIO_PIN_RESET : GPIO_PIN_SET);
    }
}

HAL_StatusTypeDef HC595_StartWritePhysical16Async(HC595_HandleTypeDef *dev,
                                                  uint16_t physical_value)
{
    if ((dev == NULL) || (dev->hspi == NULL) ||
        (dev->latch_port == NULL) || (dev->latch_pin == 0u)) {
        return HAL_ERROR;
    }
    if (dev->dma_busy || (s_dma_device != NULL)) {
        return HAL_BUSY;
    }

    if (dev->swap_bytes) {
        dev->dma_bytes[0] = (uint8_t)physical_value;
        dev->dma_bytes[1] = (uint8_t)(physical_value >> 8);
    } else {
        dev->dma_bytes[0] = (uint8_t)(physical_value >> 8);
        dev->dma_bytes[1] = (uint8_t)physical_value;
    }

    HAL_GPIO_WritePin(dev->latch_port, dev->latch_pin, GPIO_PIN_RESET);
    dev->pending_physical_value = physical_value;
    dev->dma_busy = true;
    s_dma_device = dev;

    dev->last_hal_status = HAL_SPI_Transmit_DMA(dev->hspi, dev->dma_bytes, 2u);
    if (dev->last_hal_status != HAL_OK) {
        dev->dma_busy = false;
        s_dma_device = NULL;
    }
    return dev->last_hal_status;
}

bool HC595_IsBusy(const HC595_HandleTypeDef *dev)
{
    return (dev != NULL) && dev->dma_busy;
}

void HC595_OnTxComplete(HC595_HandleTypeDef *dev)
{
    if ((dev == NULL) || !dev->dma_busy) {
        return;
    }

    while ((dev->hspi->Instance->SR & SPI_SR_BSY) != 0u) {
    }
    HAL_GPIO_WritePin(dev->latch_port, dev->latch_pin, GPIO_PIN_SET);
    HAL_GPIO_WritePin(dev->latch_port, dev->latch_pin, GPIO_PIN_RESET);
    dev->last_physical_value = dev->pending_physical_value;
    dev->last_hal_status = HAL_OK;
    dev->dma_busy = false;
    s_dma_device = NULL;
    if (dev->tx_complete_callback != NULL) {
        dev->tx_complete_callback(dev);
    }
}

void HC595_AbortAsync(HC595_HandleTypeDef *dev)
{
    if ((dev == NULL) || !dev->dma_busy) {
        return;
    }
    (void)HAL_SPI_Abort(dev->hspi);
    HAL_GPIO_WritePin(dev->latch_port, dev->latch_pin, GPIO_PIN_RESET);
    dev->dma_busy = false;
    dev->last_hal_status = HAL_ERROR;
    if (s_dma_device == dev) {
        s_dma_device = NULL;
    }
}

void HAL_SPI_TxCpltCallback(SPI_HandleTypeDef *hspi)
{
    if ((s_dma_device != NULL) && (s_dma_device->hspi == hspi)) {
        HC595_OnTxComplete(s_dma_device);
    }
}

void HAL_SPI_ErrorCallback(SPI_HandleTypeDef *hspi)
{
    if ((s_dma_device != NULL) && (s_dma_device->hspi == hspi)) {
        s_dma_device->last_hal_status = HAL_ERROR;
        s_dma_device->dma_busy = false;
        s_dma_device = NULL;
    }
}

HAL_StatusTypeDef HC595_WritePhysical16(HC595_HandleTypeDef *dev,
                                        uint16_t physical_value)
{
    uint8_t bytes[2];
    HAL_StatusTypeDef status;

    if ((dev == NULL) || (dev->hspi == NULL) ||
        (dev->latch_port == NULL) || (dev->latch_pin == 0u)) {
        return HAL_ERROR;
    }

    if (dev->swap_bytes) {
        bytes[0] = (uint8_t)physical_value;
        bytes[1] = (uint8_t)(physical_value >> 8);
    } else {
        bytes[0] = (uint8_t)(physical_value >> 8);
        bytes[1] = (uint8_t)physical_value;
    }

    HAL_GPIO_WritePin(dev->latch_port, dev->latch_pin, GPIO_PIN_RESET);
    status = HAL_SPI_Transmit(dev->hspi, bytes, 2u, 10u);
    if (status == HAL_OK) {
        HAL_GPIO_WritePin(dev->latch_port, dev->latch_pin, GPIO_PIN_SET);
        HAL_GPIO_WritePin(dev->latch_port, dev->latch_pin, GPIO_PIN_RESET);
        dev->last_physical_value = physical_value;
    } else if ((dev->noe_port != NULL) && (dev->noe_pin != 0u)) {
        HAL_GPIO_WritePin(dev->noe_port, dev->noe_pin, GPIO_PIN_SET);
    }

    dev->last_hal_status = status;
    return status;
}

HAL_StatusTypeDef HC595_WriteLogical16(HC595_HandleTypeDef *dev,
                                       uint16_t logical_value)
{
    if (dev == NULL) {
        return HAL_ERROR;
    }

    const uint16_t physical_value =
        HC595_MapLogicalToPhysical(dev, logical_value);
    const HAL_StatusTypeDef status =
        HC595_WritePhysical16(dev, physical_value);
    if (status == HAL_OK) {
        dev->last_logical_value = logical_value;
    }
    return status;
}

void HC595_ForceSafe(HC595_HandleTypeDef *dev)
{
    if (dev == NULL) {
        return;
    }

    if ((dev->noe_port != NULL) && (dev->noe_pin != 0u)) {
        HAL_GPIO_WritePin(dev->noe_port, dev->noe_pin, GPIO_PIN_SET);
    }
    if ((dev->nmr_port != NULL) && (dev->nmr_pin != 0u)) {
        HAL_GPIO_WritePin(dev->nmr_port, dev->nmr_pin, GPIO_PIN_RESET);
        HAL_GPIO_WritePin(dev->nmr_port, dev->nmr_pin, GPIO_PIN_SET);
    }
    if ((dev->latch_port != NULL) && (dev->latch_pin != 0u)) {
        HAL_GPIO_WritePin(dev->latch_port, dev->latch_pin, GPIO_PIN_RESET);
    }

    dev->last_logical_value = 0u;
    dev->last_physical_value = 0u;
}
