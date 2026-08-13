#ifndef ADC_H
#define ADC_H

#include <stdint.h>
#include <stdbool.h>
#include "stm32f1xx_hal.h"
#include "dcdc_config.h"

extern ADC_HandleTypeDef hadc1;
extern ADC_HandleTypeDef hadc2;
extern DMA_HandleTypeDef hdma_adc1;

/* ==================== ADC CONSTANTS ==================== */

/* VREFINT: Internal 1.2V reference voltage (from hardware spec).
 * Used for VDD calibration via: VDD = VREFINT × 4095 / VREFINT_raw */
#define ADC_VREFINT_UV        DCDC_ADC_VREFINT_NOMINAL_UV

/* ADC resolution: 12-bit */
#define ADC_RESOLUTION         DCDC_ADC_RESOLUTION_COUNTS

/* VDD default if VREFINT calibration fails (3.3V nominal) */
#define ADC_VDD_DEFAULT_UV     3300000U
#define ADC_VDDA_MIN_UV        2700000U
#define ADC_VDDA_MAX_UV        3600000U

/* ADC1 channel assignments:
 *   DMA scan (non-MUX):
 *     IN6  (PA6) → DCDC voltage sense
 *     IN4  (PA4) → onboard NTC
 *   Per-cell MUX scan:
 *     IN8  (PB0) → cell voltage (V_CELL)
 *     IN9  (PB1) → cell resistance (V_RC)
 *     IN5  (PA5) → external NTC bus
 *
 * ADC2 channels:
 *   IN1  (PA7) → DCDC current sense (shunt)
 *
 * Sampling times per Excel spec:
 *   ADC1: 30μs spec → 239.5 cycles @ 12MHz ≈ 20μs (max available on F1)
 *   ADC2: 5μs spec  → 55.5 cycles @ 12MHz ≈ 4.6μs (conservative)
 */

void adc_init(void);
void MX_ADC1_DMA_Init(void);

/* Read an external NTC connector channel through SN74LV4051.
 * mux_y is the physical Y input (0..7), default HW test uses Y0/ANSW_NTC1.
 * Returns a filtered raw 12-bit ADC1_IN4 value. */
bool adc_read_ntc_mux_filtered(uint8_t mux_y, uint16_t *raw_filtered);

typedef enum {
    ADC_NTC_MUX_IDLE = 0,
    ADC_NTC_MUX_BUSY,
    ADC_NTC_MUX_READY,
    ADC_NTC_MUX_ERROR
} adc_ntc_mux_status_t;

/* Non-blocking HW-test acquisition for one SN74LV4051 channel. */
bool adc_ntc_mux_init(void);
bool adc_ntc_mux_start(uint8_t mux_y);
adc_ntc_mux_status_t adc_ntc_mux_process(uint16_t *raw_filtered);
bool adc_ntc_mux_is_busy(void);

/* Scan all 8 cells sequentially via HC595 MUX.
 * Blocking call (~5ms total). Per cell reads: V_CELL, V_RC, NTC.
 * Stores raw ADC values into g_bms. */

/* Read the currently selected cell route on ADC1_IN8 (PB0).
 * The caller owns cell selection through the BLC route service. */

typedef enum
{
    ADC_CELL_IDLE = 0,
    ADC_CELL_START,
    ADC_CELL_CONVERTING,
    ADC_CELL_COMPLETE,
    ADC_CELL_ERROR
} ADC_CellScanStatus_t;

bool ADC_CellScanStart(void);
ADC_CellScanStatus_t ADC_CellScanProcess(uint16_t *raw_value);
void ADC_CellScanAbort(void);
bool ADC_CellScanIsBusy(void);

/* Read PB1/ADC1_IN9 through the injected ADC group without stopping the
 * regular ADC1/ADC2 DMA stream used by the DCDC control loop. */
bool ADC_VrcInjectedRead(uint16_t *raw_value);
/* Read a single ADC1 channel through the injected group.  This changes only
 * the injected rank and never reconfigures the DCDC regular ADC1/ADC2 DMA. */
bool ADC_InjectedReadChannel(uint32_t channel, uint16_t *raw_value);

/* Read VREFINT (internal 1.2V reference) — used for VDD calibration.
 * Returns raw 12-bit ADC value. Must not be called during DMA scan. */
uint32_t adc_read_vrefint(void);
uint32_t adc_get_vrefint_raw(void);

/* Get calibrated VDD in microvolts (updated after VREFINT read at init). */
uint32_t adc_get_vdd_uv(void);
bool adc_is_vdda_valid(void);

/* Read PA6/PA7 once while the synchronized DCDC DMA path is stopped. */
bool adc_read_dcdc_feedback_raw(uint16_t *voltage_raw,
                                uint16_t *current_raw);

#endif // ADC_H
