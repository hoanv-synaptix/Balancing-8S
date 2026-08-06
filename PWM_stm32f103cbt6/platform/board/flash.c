#include "flash.h"
#include "main.h"
#include <string.h>

/* Enable CRC peripheral clock (APB1 bus). */
void crc_init(void) {
    RCC->AHBENR |= (1U << 6);  /* CRCEN — CRC clock enable */
}

/* STM32F103 CRC32 via direct CMSIS register access. */
uint32_t flash_crc32(const void *data, uint32_t len) {
    /* STM32F103 CRC peripheral uses direct CMSIS access.
     * Hardware computes CRC32 (Ethernet polynomial) byte-by-byte.
     * Initial value: 0xFFFFFFFF, final XOR: 0xFFFFFFFF. */
    const uint8_t *p = (const uint8_t *)data;
    volatile uint32_t *crc_dr = (volatile uint32_t *)0x40023000U;
    volatile uint32_t *crc_cr = (volatile uint32_t *)(0x40023000U + 0x08U);

    *crc_cr = 1U; /* RESET bit */
    for (uint32_t i = 0; i < len; i++) {
        (void)(*crc_dr);
        *crc_dr = p[i];
    }
    return (*crc_dr) ^ 0xFFFFFFFFU;
}

bool settings_load(settings_t *s) {
    /* Read settings struct from flash */
    uint32_t *src = (uint32_t *)FLASH_SETTINGS_ADDR;
    uint32_t *dst = (uint32_t *)s;
    for (size_t i = 0; i < sizeof(settings_t) / 4; i++) {
        dst[i] = src[i];
    }
    return settings_validate(s);
}

bool settings_save(const settings_t *s) {
    settings_t tmp;
    memcpy(&tmp, s, sizeof(tmp));

    /* Compute CRC over all fields except the CRC field itself */
    tmp.crc = 0;
    uint32_t crc = flash_crc32(&tmp, offsetof(settings_t, crc));
    ((settings_t *)&tmp)->crc = crc;

    /* Unlock flash */
    HAL_FLASH_Unlock();

    /* Erase the settings page */
    FLASH_EraseInitTypeDef erase;
    erase.TypeErase = FLASH_TYPEERASE_PAGES;
    erase.PageAddress = FLASH_SETTINGS_ADDR;
    erase.NbPages = 1;
    uint32_t page_error = 0;
    if (HAL_FLASHEx_Erase(&erase, &page_error) != HAL_OK) {
        HAL_FLASH_Lock();
        return false;
    }

    /* Write settings (word by word) */
    uint32_t *src = (uint32_t *)&tmp;
    uint32_t *addr = (uint32_t *)FLASH_SETTINGS_ADDR;
    for (size_t i = 0; i < (sizeof(settings_t) + 3) / 4; i++) {
        if (HAL_FLASH_Program(FLASH_TYPEPROGRAM_WORD, (uint32_t)&addr[i], src[i]) != HAL_OK) {
            HAL_FLASH_Lock();
            return false;
        }
    }

    HAL_FLASH_Lock();
    return true;
}

bool settings_validate(const settings_t *s) {
    if (s == NULL) return false;

    /* Compute CRC and compare */
    settings_t tmp;
    memcpy(&tmp, s, sizeof(tmp));
    uint32_t stored_crc = tmp.crc;
    tmp.crc = 0;
    uint32_t computed = flash_crc32(&tmp, offsetof(settings_t, crc));
    return stored_crc == computed;
}

void settings_get_defaults(settings_t *s) {
    memset(s, 0, sizeof(*s));
    s->voltage_diff_threshold = 50;       /* 0.05V = 50mV */
    s->balance_current_ma = 2000;         /* 2.0A */
    s->overtemp_threshold = 55;            /* 55°C */
    s->overvoltage_threshold = 4250;       /* 4.25V/cell */
    s->undervoltage_threshold = 3000;     /* 3.00V/cell */
    s->oc_threshold_ma = 3000;            /* 3.0A */
    s->enabled_cells = 0xFF;              /* all 8 cells enabled */
}
