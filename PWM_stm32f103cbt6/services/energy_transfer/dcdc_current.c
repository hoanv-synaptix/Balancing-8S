#include "dcdc_current.h"

#include "main.h"
#include "bms_data.h"
#include "dcdc_config.h"
#include "adc.h"

static volatile bool s_running;
static volatile uint32_t s_sequence;
static volatile uint32_t s_timestamp_us;
static DCDC_AdcCalibration_t s_calibration;
static volatile int32_t s_current_ma_per_raw_q16;
static volatile bool s_capture_active;
static volatile bool s_capture_decay;
static volatile bool s_capture_decay_complete;
static volatile uint32_t s_capture_decay_samples;
static volatile uint32_t s_capture_decay_duration_us;
static volatile int64_t s_capture_q_mA_us;
static volatile int64_t s_capture_current_sum_ma;
static volatile int32_t s_capture_current_min_ma;
static volatile int32_t s_capture_current_max_ma;
static volatile uint32_t s_capture_sample_count;
static volatile uint32_t s_capture_duration_us;
static volatile uint32_t s_capture_flags;

#define DCDC_CHARGE_SAMPLE_DT_US \
    (DCDC_CONTROL_LOOP_PERIOD_NS / 1000UL)

static void dcdc_current_prepare_fast_scale(void)
{
    const uint32_t vdda_uv = adc_get_vdd_uv();
    if (vdda_uv == 0U || s_calibration.current_gain_num <= 0 ||
        s_calibration.current_gain_den <= 0) {
        s_current_ma_per_raw_q16 = 0;
        return;
    }
    s_current_ma_per_raw_q16 = DCDC_CalculatePa7MaPerRawQ16(
        vdda_uv, &s_calibration);
}

static int32_t dcdc_current_raw_to_ma_signed(uint16_t raw)
{
    const int32_t corrected_raw = (int32_t)raw -
                                  s_calibration.current_offset_raw;
    return (int32_t)(((int64_t)corrected_raw *
                      s_current_ma_per_raw_q16) >> 16) *
                      DCDC_TRANSFER_CURRENT_SIGN;
}

/** @brief Initialize PA7 current acquisition in the stopped state. */
void dcdc_current_init(void)
{
    s_running = false;
    s_sequence = 0U;
    s_timestamp_us = 0U;
    s_capture_active = false;
    s_capture_decay = false;
    s_capture_decay_complete = false;
    s_capture_decay_samples = 0U;
    s_capture_decay_duration_us = 0U;
    s_capture_q_mA_us = 0;
    s_capture_current_sum_ma = 0;
    s_capture_current_min_ma = 0;
    s_capture_current_max_ma = 0;
    s_capture_sample_count = 0U;
    s_capture_duration_us = 0U;
    s_capture_flags = 0U;
    s_calibration.vdda_uv = adc_get_vdd_uv();
    s_calibration.current_offset_raw = 0;
    s_calibration.current_gain_num = DCDC_PA7_CURRENT_CORRECTION_NUM;
    s_calibration.current_gain_den = DCDC_PA7_CURRENT_CORRECTION_DEN;
    s_calibration.valid = 1U;
    dcdc_current_prepare_fast_scale();
}

/** @brief Enable scheduler-driven ADC2 current sampling. */
void dcdc_current_start(void)
{
    if (s_running) {
        return;
    }

    /* ADC2 is the slave in ADC1/ADC2 regular-simultaneous mode.  ADC1 DMA
     * publishes both PA6 and PA7 values from the same timer trigger. */
    g_bms.adc_dcdc_current = 0;
    s_sequence = 0U;
    s_timestamp_us = 0U;
    dcdc_current_prepare_fast_scale();
    s_running = true;
}

/** @brief Stop ADC2 current sampling and release the conversion. */
void dcdc_current_stop(void)
{
    if (!s_running) {
        return;
    }
    s_running = false;
}

/** @brief Acquire one PA7 sample and publish a sequence-stamped result. */
bool dcdc_current_process(void)
{
    /* Sampling is performed by the synchronized ADC1/ADC2 DMA path. */
    return s_running;
}

/** @brief Publish the ADC2 half of a synchronized PA6/PA7 sample pair. */
void dcdc_current_publish_raw(uint16_t raw, uint32_t timestamp_us)
{
    if (!s_running) {
        return;
    }
    g_bms.adc_dcdc_current = (int16_t)raw;
    s_sequence++;
    s_timestamp_us = timestamp_us;

    if (s_capture_active) {
        if (s_current_ma_per_raw_q16 <= 0) {
            s_capture_flags |= DCDC_CHARGE_CAPTURE_FLAG_INVALID_SAMPLE;
            return;
        }
        const int32_t current_ma = dcdc_current_raw_to_ma_signed(raw);
        if (current_ma < 0) {
            s_capture_flags |= DCDC_CHARGE_CAPTURE_FLAG_REVERSE_CURRENT;
        }
        s_capture_q_mA_us += (int64_t)current_ma *
                             (int64_t)DCDC_CHARGE_SAMPLE_DT_US;
        s_capture_current_sum_ma += current_ma;
        if (s_capture_sample_count == 0U ||
            current_ma < s_capture_current_min_ma) {
            s_capture_current_min_ma = current_ma;
        }
        if (s_capture_sample_count == 0U ||
            current_ma > s_capture_current_max_ma) {
            s_capture_current_max_ma = current_ma;
        }
        s_capture_sample_count++;
        s_capture_duration_us += DCDC_CHARGE_SAMPLE_DT_US;

        if (s_capture_decay) {
            s_capture_decay_duration_us += DCDC_CHARGE_SAMPLE_DT_US;
            const int32_t magnitude = (current_ma < 0) ? -current_ma : current_ma;
            if (magnitude < DCDC_V4_DECAY_ZERO_CURRENT_MA) {
                s_capture_decay_samples++;
                if (s_capture_decay_samples >= DCDC_V4_DECAY_ZERO_SAMPLES) {
                    s_capture_decay_complete = true;
                }
            } else {
                s_capture_decay_samples = 0U;
            }
            if (s_capture_decay_duration_us >=
                DCDC_V4_DECAY_TIMEOUT_MS * 1000UL) {
                s_capture_flags |= DCDC_CHARGE_CAPTURE_FLAG_DECAY_TIMEOUT;
                s_capture_decay_complete = true;
            }
        }
    }
}

/** @brief Read the latest calibrated PA7 current sample. */
bool dcdc_current_get_sample(DCDC_CurrentSample_t *sample)
{
    /* Output of the PLECS current feedback sensor, after offset/gain
     * calibration and before the inner current PI. */
    if (sample == NULL) {
        return false;
    }
    *sample = (DCDC_CurrentSample_t){0};
    if (!s_running || s_sequence == 0U) {
        return false;
    }
    sample->raw = g_bms.adc_dcdc_current;
    sample->current_ma = DCDC_ConvertPa7ToCurrentMa(
        (uint16_t)sample->raw, adc_get_vdd_uv(), &s_calibration);
    sample->sequence = s_sequence;
    sample->timestamp_us = s_timestamp_us;
    sample->valid = true;
    return true;
}

/** @brief Install validated current offset/gain calibration in RAM. */
bool dcdc_current_set_calibration(const DCDC_AdcCalibration_t *calibration)
{
    if (calibration == NULL || !calibration->valid ||
        calibration->current_offset_raw < 0 ||
        calibration->current_offset_raw >= DCDC_ADC_RESOLUTION_COUNTS ||
        calibration->current_gain_num <= 0 ||
        calibration->current_gain_num > DCDC_CURRENT_CAL_GAIN_MAX ||
        calibration->current_gain_den <= 0 ||
        calibration->current_gain_den > DCDC_CURRENT_CAL_GAIN_MAX) {
        return false;
    }
    s_calibration = *calibration;
    dcdc_current_prepare_fast_scale();
    return true;
}

uint16_t dcdc_current_get_raw_fast(void)
{
    return s_running ? (uint16_t)g_bms.adc_dcdc_current : 0U;
}

int32_t dcdc_current_raw_to_ma_fast(uint16_t raw)
{
    const int32_t corrected_raw = (int32_t)raw -
                                  s_calibration.current_offset_raw;
    if (corrected_raw <= 0) {
        return 0;
    }
    return (int32_t)(((int64_t)corrected_raw * s_current_ma_per_raw_q16) >> 16);
}

int32_t dcdc_current_get_measurable_max_ma(void)
{
    return DCDC_ConvertPa7ToCurrentMa(
        (uint16_t)(DCDC_ADC_RESOLUTION_COUNTS - 1U),
        adc_get_vdd_uv(), &s_calibration);
}

/** @brief Report whether PA7 current calibration is usable. */
bool dcdc_current_is_calibrated(void)
{
    return s_calibration.valid != 0U && s_calibration.current_gain_den != 0;
}

void DCDC_ChargeCaptureBegin(void)
{
    s_capture_active = true;
    s_capture_decay = false;
    s_capture_decay_complete = false;
    s_capture_decay_samples = 0U;
    s_capture_decay_duration_us = 0U;
    s_capture_q_mA_us = 0;
    s_capture_current_sum_ma = 0;
    s_capture_current_min_ma = 0;
    s_capture_current_max_ma = 0;
    s_capture_sample_count = 0U;
    s_capture_duration_us = 0U;
    s_capture_flags = 0U;
}

void DCDC_ChargeCaptureBeginDecay(void)
{
    if (s_capture_active && !s_capture_decay) {
        s_capture_decay = true;
        s_capture_decay_complete = false;
        s_capture_decay_samples = 0U;
        s_capture_decay_duration_us = 0U;
    }
}

bool DCDC_ChargeCaptureDecayComplete(void)
{
    return !s_capture_active || !s_capture_decay ||
           s_capture_decay_complete;
}

bool DCDC_ChargeCaptureSnapshot(DCDC_ChargeSnapshot_t *snapshot)
{
    if (snapshot == NULL || !s_capture_active) {
        return false;
    }
    snapshot->q_mA_us = s_capture_q_mA_us;
    snapshot->current_avg_ma = (s_capture_sample_count == 0U) ? 0 :
        (int32_t)(s_capture_current_sum_ma / (int64_t)s_capture_sample_count);
    snapshot->current_min_ma = s_capture_current_min_ma;
    snapshot->current_max_ma = s_capture_current_max_ma;
    snapshot->sample_count = s_capture_sample_count;
    snapshot->duration_us = s_capture_duration_us;
    snapshot->flags = s_capture_flags;
    return true;
}

void DCDC_ChargeCaptureEnd(DCDC_ChargeSnapshot_t *snapshot)
{
    (void)DCDC_ChargeCaptureSnapshot(snapshot);
    s_capture_active = false;
    s_capture_decay = false;
}
