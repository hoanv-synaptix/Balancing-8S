#ifndef DWIN_CONFIG_H
#define DWIN_CONFIG_H

#include <stdbool.h>
#include <stdint.h>

#define DWIN_CONFIG_MAGIC        0x44574346UL
#define DWIN_CONFIG_VERSION      1U
#define DWIN_CONFIG_DELTA_MIN_CV 5U
#define DWIN_CONFIG_DELTA_MAX_CV 200U
#define DWIN_CONFIG_CURRENT_MIN_CA 10U
#define DWIN_CONFIG_CURRENT_MAX_CA 200U
#define DWIN_CONFIG_TEMP_MIN_C    35U
#define DWIN_CONFIG_TEMP_MAX_C    99U

typedef struct {
    uint32_t magic;
    uint16_t version;
    uint16_t size;
    uint16_t delta_voltage_cV;
    uint16_t balance_current_cA;
    uint16_t overtemperature_c;
    uint32_t sequence;
    uint32_t crc32;
} DWIN_BlcConfig_t;

void DWIN_ConfigDefaults(DWIN_BlcConfig_t *config);
bool DWIN_ConfigValidate(const DWIN_BlcConfig_t *config);
bool DWIN_ConfigLoad(DWIN_BlcConfig_t *config);
bool DWIN_ConfigSave(const DWIN_BlcConfig_t *config);

#endif
