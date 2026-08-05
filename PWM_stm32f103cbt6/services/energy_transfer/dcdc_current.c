#include "dcdc_current.h"

#include "main.h"
#include "bms_data.h"
#include "dcdc_config.h"

extern ADC_HandleTypeDef hadc2;

static volatile bool s_running;
static volatile uint32_t s_sequence;
static volatile uint32_t s_timestamp_us;
static DCDC_AdcCalibration_t s_calibration;

/** @brief Initialize PA7 current acquisition in the stopped state. */
void dcdc_current_init(void)
{
    s_running = false;
    s_sequence = 0U;
    s_timestamp_us = 0U;
    s_calibration.valid = 0U;
}

/** @brief Enable scheduler-driven ADC2 current sampling. */
void dcdc_current_start(void)
{
    if (s_running) {
        return;
    }

    /* ADC2 is sampled by the scheduler.  STM32F1 does not provide an
     * independent ADC2 DMA path in this design, so no DMA ownership is
     * claimed here. */
    ADC2->CR2 &= ~ADC_CR2_DMA;
    s_running = true;
}

/** @brief Stop ADC2 current sampling and release the conversion. */
void dcdc_current_stop(void)
{
    if (!s_running) {
        return;
    }
    s_running = false;
    (void)HAL_ADC_Stop(&hadc2);
}

/** @brief Acquire one PA7 sample and publish a sequence-stamped result. */
bool dcdc_current_process(void)
{
    /* PLECS current-sensor sampling point.  ADC2 is scheduled separately
     * because this STM32F1 design does not use an ADC2 DMA stream. */
    uint16_t raw;

    if (!s_running) {
        return false;
    }
    if (HAL_ADC_Start(&hadc2) != HAL_OK ||
        HAL_ADC_PollForConversion(&hadc2,
                                  DCDC_CURRENT_ADC_TIMEOUT_MS) != HAL_OK) {
        (void)HAL_ADC_Stop(&hadc2);
        return false;
    }

    raw = (uint16_t)HAL_ADC_GetValue(&hadc2);
    (void)HAL_ADC_Stop(&hadc2);
    g_bms.adc_dcdc_current = (int16_t)raw;
    s_sequence++;
    s_timestamp_us = HAL_GetTick() * 1000UL;
    return true;
}

/** @brief Read the latest calibrated PA7 current sample. */
bool dcdc_current_get_sample(DCDC_CurrentSample_t *sample)
{
    /* Output of the PLECS current feedback sensor, after offset/gain
     * calibration and before the inner current PI. */
    if (sample == NULL || s_sequence == 0U) {
        return false;
    }
    sample->raw = g_bms.adc_dcdc_current;
    sample->current_ma = DCDC_ConvertPa7ToCurrentMa(
        (uint16_t)sample->raw, &s_calibration);
    sample->sequence = s_sequence;
    sample->timestamp_us = s_timestamp_us;
    sample->valid = true;
    return true;
}

/** @brief Install validated current offset/gain calibration in RAM. */
bool dcdc_current_set_calibration(const DCDC_AdcCalibration_t *calibration)
{
    if (calibration == NULL || !calibration->valid ||
        calibration->current_gain_den == 0) {
        return false;
    }
    s_calibration = *calibration;
    return true;
}

/** @brief Report whether PA7 current calibration is usable. */
bool dcdc_current_is_calibrated(void)
{
    return s_calibration.valid != 0U && s_calibration.current_gain_den != 0;
}
