/*
 * dcdc_current.h — DCDC current (ADC2) sampling.
 *
 * Architecture: ADC1/ADC2 regular-simultaneous mode, PWM-synchronized by
 * TIM1 -> TIM3 TRGO at 10 kHz. ADC1 DMA publishes the packed sample pair.
 *
 * Hardware: STM32F103 ADC2 has a dedicated DMA channel (DMA1 Channel 2).
 * Sample time: 55.5 cycles ≈ 4.6μs (spec = 5μs).
 *
 * Coordination:
 *   - dcdc_current_start/stop mirrors dcdc_voltage_start/stop.
 *   - BLC owns ADC1 exclusively during cell measurement gaps.
 */

#ifndef DCDC_CURRENT_H
#define DCDC_CURRENT_H

#include <stdbool.h>
#include <stdint.h>
#include "dcdc_config.h"

typedef struct
{
    int16_t raw;
    int32_t current_ma;
    uint32_t sequence;
    uint32_t timestamp_us;
    bool valid;
} DCDC_CurrentSample_t;

typedef struct
{
    int64_t q_mA_us;
    int32_t current_avg_ma;
    int32_t current_min_ma;
    int32_t current_max_ma;
    uint32_t sample_count;
    uint32_t duration_us;
    uint32_t flags;
} DCDC_ChargeSnapshot_t;

void dcdc_current_init(void);
void dcdc_current_start(void);
void dcdc_current_stop(void);
bool dcdc_current_process(void);
void dcdc_current_publish_raw(uint16_t raw, uint32_t timestamp_us);
uint16_t dcdc_current_get_raw_fast(void);
int32_t dcdc_current_raw_to_ma_fast(uint16_t raw);
int32_t dcdc_current_get_measurable_max_ma(void);
bool dcdc_current_get_sample(DCDC_CurrentSample_t *sample);
bool dcdc_current_set_calibration(const DCDC_AdcCalibration_t *calibration);
bool dcdc_current_is_calibrated(void);
void DCDC_ChargeCaptureBegin(void);
void DCDC_ChargeCaptureBeginDecay(void);
bool DCDC_ChargeCaptureDecayComplete(void);
bool DCDC_ChargeCaptureSnapshot(DCDC_ChargeSnapshot_t *snapshot);
void DCDC_ChargeCaptureEnd(DCDC_ChargeSnapshot_t *snapshot);

#endif /* DCDC_CURRENT_H */
