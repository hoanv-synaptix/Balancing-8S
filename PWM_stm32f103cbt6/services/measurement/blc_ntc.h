#ifndef BLC_NTC_H
#define BLC_NTC_H

#include <stdbool.h>
#include <stdint.h>

#define BLC_NTC_CELL_COUNT 8U
#define BLC_NTC_PULLUP_OHM 150000UL
#define BLC_NTC_R25_DEFAULT_OHM 10000UL
#define BLC_NTC_BETA_DEFAULT 3950UL
#define BLC_NTC_R25_MIN_OHM 1000UL
#define BLC_NTC_R25_MAX_OHM 1000000UL
#define BLC_NTC_BETA_MIN 1000UL
#define BLC_NTC_BETA_MAX 6000UL
#define BLC_NTC_SAMPLE_COUNT 8U
#define BLC_NTC_MUX_OFF_WAIT_MS 10UL
#define BLC_NTC_MUX_SETTLE_MS 50UL
#define BLC_NTC_SAMPLE_INTERVAL_MS 10UL
#define BLC_NTC_DEFAULT_SCAN_INTERVAL_MS 3000UL
#define BLC_NTC_DISPLAY_IIR_DIVISOR 16L
#define BLC_NTC_RAW_LOW_RAIL 1U
#define BLC_NTC_RAW_HIGH_RAIL 4094U
#define BLC_NTC_RUNTIME_LOG_ENABLED 0U

typedef enum {
    BLC_NTC_FLAG_NONE = 0U,
    BLC_NTC_FLAG_ADC_ERROR = (1UL << 0),
    BLC_NTC_FLAG_RAW_LOW_SHORT = (1UL << 1),
    BLC_NTC_FLAG_RAW_HIGH_OPEN = (1UL << 2),
    BLC_NTC_FLAG_PROFILE_PROVISIONAL = (1UL << 3)
} BLC_NtcFlag_t;

typedef struct {
    uint32_t r25_ohm;
    uint32_t beta;
    bool provisional;
} BLC_NtcConfig_t;

typedef struct {
    bool valid;
    uint16_t raw;
    uint32_t resistance_ohm;
    int16_t temperature_x10;
    int16_t temperature_filtered_x10;
    bool filtered_valid;
    uint16_t sample_span_raw;
    uint32_t flags;
    uint32_t timestamp_ms;
} BLC_NtcRecord_t;

void BLC_Ntc_Init(void);
void BLC_Ntc_Process(uint32_t now_ms, bool injected_available);
void BLC_Ntc_SetScanIntervalMs(uint32_t interval_ms);
bool BLC_Ntc_RequestFullScan(void);
bool BLC_Ntc_SetConfig(uint32_t r25_ohm, uint32_t beta);
const BLC_NtcConfig_t *BLC_Ntc_GetConfig(void);
const BLC_NtcRecord_t *BLC_Ntc_GetRecord(uint8_t cell);
uint32_t BLC_Ntc_GetScanGeneration(void);
void BLC_Ntc_Evaluate(uint8_t cell, const uint16_t raw_samples[BLC_NTC_SAMPLE_COUNT],
                      uint32_t timestamp_ms, uint32_t flags);

#endif
