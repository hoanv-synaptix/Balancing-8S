#include "dwin_config.h"

#include "stm32f1xx_hal.h"
#include <stddef.h>

#define DWIN_CONFIG_FLASH_BASE 0x0801F800UL
#define DWIN_CONFIG_SLOT_SIZE  1024U

static uint32_t crc32_bytes(const uint8_t *data, uint32_t length)
{
    uint32_t crc = 0xFFFFFFFFUL;
    for (uint32_t i = 0U; i < length; ++i) {
        crc ^= data[i];
        for (uint8_t bit = 0U; bit < 8U; ++bit) {
            crc = (crc & 1U) ? ((crc >> 1U) ^ 0xEDB88320UL) : (crc >> 1U);
        }
    }
    return ~crc;
}

static uint32_t config_crc(const DWIN_BlcConfig_t *config)
{
    return crc32_bytes((const uint8_t *)config,
                       (uint32_t)offsetof(DWIN_BlcConfig_t, crc32));
}

void DWIN_ConfigDefaults(DWIN_BlcConfig_t *config)
{
    if (config == NULL) return;
    *config = (DWIN_BlcConfig_t){
        .magic = DWIN_CONFIG_MAGIC,
        .version = DWIN_CONFIG_VERSION,
        .size = sizeof(DWIN_BlcConfig_t),
        .delta_voltage_cV = 62U,
        .balance_current_cA = 100U,
        .overtemperature_c = 99U,
        .sequence = 0U,
        .crc32 = 0U
    };
}

bool DWIN_ConfigValidate(const DWIN_BlcConfig_t *config)
{
    return config != NULL && config->magic == DWIN_CONFIG_MAGIC &&
           config->version == DWIN_CONFIG_VERSION &&
           config->size == sizeof(DWIN_BlcConfig_t) &&
           config->delta_voltage_cV >= DWIN_CONFIG_DELTA_MIN_CV &&
           config->delta_voltage_cV <= DWIN_CONFIG_DELTA_MAX_CV &&
           config->balance_current_cA >= DWIN_CONFIG_CURRENT_MIN_CA &&
           config->balance_current_cA <= DWIN_CONFIG_CURRENT_MAX_CA &&
           config->overtemperature_c >= DWIN_CONFIG_TEMP_MIN_C &&
           config->overtemperature_c <= DWIN_CONFIG_TEMP_MAX_C &&
           config_crc(config) == config->crc32;
}

static bool config_ranges_valid(const DWIN_BlcConfig_t *config)
{
    return config != NULL &&
           config->delta_voltage_cV >= DWIN_CONFIG_DELTA_MIN_CV &&
           config->delta_voltage_cV <= DWIN_CONFIG_DELTA_MAX_CV &&
           config->balance_current_cA >= DWIN_CONFIG_CURRENT_MIN_CA &&
           config->balance_current_cA <= DWIN_CONFIG_CURRENT_MAX_CA &&
           config->overtemperature_c >= DWIN_CONFIG_TEMP_MIN_C &&
           config->overtemperature_c <= DWIN_CONFIG_TEMP_MAX_C;
}

static const DWIN_BlcConfig_t *slot(uint8_t index)
{
    return (const DWIN_BlcConfig_t *)(DWIN_CONFIG_FLASH_BASE +
                                      ((uint32_t)index * DWIN_CONFIG_SLOT_SIZE));
}

bool DWIN_ConfigLoad(DWIN_BlcConfig_t *config)
{
    const DWIN_BlcConfig_t *best = NULL;
    for (uint8_t i = 0U; i < 2U; ++i) {
        const DWIN_BlcConfig_t *candidate = slot(i);
        if (DWIN_ConfigValidate(candidate) &&
            (best == NULL || candidate->sequence > best->sequence)) {
            best = candidate;
        }
    }
    if (best == NULL || config == NULL) return false;
    *config = *best;
    return true;
}

bool DWIN_ConfigSave(const DWIN_BlcConfig_t *config)
{
    DWIN_BlcConfig_t record;
    DWIN_BlcConfig_t current;
    uint8_t target = 0U;
    FLASH_EraseInitTypeDef erase = {0};
    uint32_t error = 0U;

    if (config == NULL) return false;
    record = *config;
    record.magic = DWIN_CONFIG_MAGIC;
    record.version = DWIN_CONFIG_VERSION;
    record.size = sizeof(DWIN_BlcConfig_t);
    if (!config_ranges_valid(&record)) return false;
    if (DWIN_ConfigLoad(&current)) {
        if (current.delta_voltage_cV == record.delta_voltage_cV &&
            current.balance_current_cA == record.balance_current_cA &&
            current.overtemperature_c == record.overtemperature_c) return true;
        record.sequence = current.sequence + 1U;
        target = (current.sequence & 1U) ? 0U : 1U;
    }
    record.crc32 = config_crc(&record);

    HAL_FLASH_Unlock();
    erase.TypeErase = FLASH_TYPEERASE_PAGES;
    erase.PageAddress = DWIN_CONFIG_FLASH_BASE +
                        ((uint32_t)target * DWIN_CONFIG_SLOT_SIZE);
    erase.NbPages = 1U;
    if (HAL_FLASHEx_Erase(&erase, &error) != HAL_OK) {
        HAL_FLASH_Lock();
        return false;
    }
    const uint32_t address = DWIN_CONFIG_FLASH_BASE +
                             ((uint32_t)target * DWIN_CONFIG_SLOT_SIZE);
    const uint16_t *words = (const uint16_t *)&record;
    for (uint32_t i = 0U; i < sizeof(record) / 2U; ++i) {
        if (HAL_FLASH_Program(FLASH_TYPEPROGRAM_HALFWORD,
                              address + i * 2U, words[i]) != HAL_OK) {
            HAL_FLASH_Lock();
            return false;
        }
    }
    HAL_FLASH_Lock();
    return DWIN_ConfigValidate((const DWIN_BlcConfig_t *)address);
}
