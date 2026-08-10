#include "dcdc_voltage.h"

#include "main.h"
#include "bms_data.h"
#include "adc.h"
#include "dcdc_config.h"
#include "dcdc_current.h"
#include "dcdc_power.h"
#include "phase_pwm.h"
#include "logger.h"

extern ADC_HandleTypeDef hadc1;
extern ADC_HandleTypeDef hadc2;
extern DMA_HandleTypeDef hdma_adc1;
extern TIM_HandleTypeDef htim3;

static uint32_t s_voltage_buffer[DCDC_VOLTAGE_DMA_SAMPLE_COUNT];
static volatile bool s_configured;
static volatile bool s_running;
static volatile uint32_t s_sequence;
static volatile uint32_t s_timestamp_us;
static volatile uint16_t s_raw_voltage_protection;

volatile bool g_dcdc_dma_error = false;
volatile bool g_dcdc_adc_error = false;
volatile uint32_t g_dcdc_adc_callback_count = 0U;
volatile uint32_t g_dcdc_adc_half_transfer_count = 0U;
volatile uint32_t g_dcdc_dma_error_count = 0U;
volatile uint32_t g_dcdc_adc_error_count = 0U;
volatile uint32_t g_dcdc_last_dma_isr = 0U;
volatile uint32_t g_dcdc_last_adc_error = 0U;
volatile uint32_t g_dcdc_last_callback_ms = 0U;

/** @brief Configure ADC1/TIM3 for the PA6 voltage feedback path. */
static void dcdc_voltage_configure_adc(void)
{
    hadc1.Init.ExternalTrigConv = ADC_EXTERNALTRIGCONV_T3_TRGO;
    hadc2.Init.ExternalTrigConv = ADC_SOFTWARE_START;

    ADC1->CR2 = (ADC1->CR2 & ~(ADC_CR2_EXTSEL | ADC_CR2_EXTTRIG)) |
                (DCDC_ADC1_EXTSEL_TIM3_TRGO << 17) |
                (0x1U << 20);
    ADC1->CR1 &= ~(ADC_CR1_SCAN | ADC_CR1_EOSIE);
    ADC1->SQR1 = 0U;
    ADC1->SQR3 = DCDC_VOLTAGE_ADC_CHANNEL;
    ADC1->SMPR2 &= ~(7U << (DCDC_VOLTAGE_ADC_CHANNEL * 3U));
    ADC1->SMPR2 |= (6U << (DCDC_VOLTAGE_ADC_CHANNEL * 3U));

    /* ADC2 is the slave in regular simultaneous mode. */
    ADC2->CR1 &= ~ADC_CR1_SCAN;
    ADC2->SQR1 = 0U;
    ADC2->SQR3 = DCDC_CURRENT_ADC_CHANNEL;
    ADC2->SMPR2 &= ~(7U << (DCDC_CURRENT_ADC_CHANNEL * 3U));
    ADC2->SMPR2 |= (6U << (DCDC_CURRENT_ADC_CHANNEL * 3U));
    ADC2->CR2 = (ADC2->CR2 & ~(ADC_CR2_EXTSEL | ADC_CR2_EXTTRIG)) |
                ADC_SOFTWARE_START;

    /* Set Dual Mode directly without calling HAL_ADCEx_MultiModeConfigChannel
     * which fails if ADON is already set. */
    ADC1->CR1 = (ADC1->CR1 & ~ADC_CR1_DUALMOD) | ADC_DUALMODE_REGSIMULT;
}

static bool dcdc_voltage_adc2_ready(void)
{
    return (ADC2->SQR3 & ADC_SQR3_SQ1) == DCDC_CURRENT_ADC_CHANNEL &&
           (ADC2->CR2 & ADC_CR2_ADON) != 0U &&
           (ADC2->CR2 & ADC_CR2_EXTTRIG) != 0U;
}

/** @brief Restore ADC1 software-trigger configuration for BLC ownership. */
static void dcdc_voltage_restore_adc_software(void)
{
    hadc1.Init.ExternalTrigConv = ADC_SOFTWARE_START;
    ADC1->CR2 &= ~(ADC_CR2_EXTSEL | ADC_CR2_EXTTRIG);
    ADC1->CR1 &= ~ADC_CR1_EOSIE;
}

/**
 * @brief Publish an ADC1 DMA block only when it belongs to DCDC voltage.
 *
 * HAL_ADC_Start_DMA() routes the DMA transfer-complete event through the
 * ADC handle callback.  Using HAL_DMAConvCpltCallback() here does not update
 * the voltage sequence on STM32F1, so PA6 appears permanently stale even
 * though ADC1 may still be converting.
 *
 * @param hadc ADC handle that completed its DMA conversion block.
 */
static uint32_t s_v_filter_sum = 0U;
static uint16_t s_v_filter_buf[16] = {0};
static uint8_t s_v_filter_idx = 0U;
static bool s_v_filter_init = false;

void HAL_ADC_ConvCpltCallback(ADC_HandleTypeDef *hadc)
{
    if (hadc != &hadc1) {
        return;
    }

    const uint32_t packed_sample = s_voltage_buffer[0];
    const uint16_t raw_v = (uint16_t)(packed_sample & 0x0FFFU);
    const uint16_t current_raw =
        (uint16_t)((packed_sample >> 16) & 0x0FFFU);

    g_dcdc_adc_callback_count++;
    g_dcdc_last_callback_ms = HAL_GetTick();
    s_raw_voltage_protection = raw_v;

    if (!s_v_filter_init) {
        for (uint8_t i = 0U; i < 16U; i++) {
            s_v_filter_buf[i] = raw_v;
        }
        s_v_filter_sum = (uint32_t)raw_v * 16U;
        s_v_filter_init = true;
    } else {
        s_v_filter_sum -= s_v_filter_buf[s_v_filter_idx];
        s_v_filter_buf[s_v_filter_idx] = raw_v;
        s_v_filter_sum += raw_v;
        s_v_filter_idx = (s_v_filter_idx + 1U) & 15U;
    }

    g_bms.adc_dcdc_voltage = (uint16_t)((s_v_filter_sum + 8U) >> 4);

    s_sequence++;
    s_timestamp_us = HAL_GetTick() * 1000UL;
    /* In STM32F1 regular simultaneous dual mode, ADC1 DMA receives the
     * packed ADC1/ADC2 result: ADC1 is in the low half-word and ADC2 (PA7)
     * is in the high half-word.  ADC2->DR is not the synchronized DMA pair. */
    dcdc_current_publish_raw(current_raw, s_timestamp_us);
    DCDC_PowerControlTick();
}

void HAL_ADC_ErrorCallback(ADC_HandleTypeDef *hadc)
{
    if (hadc != &hadc1) {
        return;
    }
    g_dcdc_adc_error_count++;
    g_dcdc_last_adc_error = hadc->ErrorCode;
    g_dcdc_adc_error = true;
}

void dcdc_voltage_record_dma_irq(uint32_t dma_isr)
{
    g_dcdc_last_dma_isr = dma_isr;
    if ((dma_isr & DMA_ISR_HTIF1) != 0U) {
        g_dcdc_adc_half_transfer_count++;
    }
    if ((dma_isr & DMA_ISR_TEIF1) != 0U) {
        g_dcdc_dma_error_count++;
        g_dcdc_dma_error = true;
    }
}

/** @brief Configure PA6 acquisition without starting the DCDC plant. */
bool dcdc_voltage_init(void)
{
    HAL_TIM_Base_Stop(&htim3);

    const uint32_t timer_clock_hz = HAL_RCC_GetPCLK1Freq() * 2UL;
    const uint32_t half_pwm_ticks = timer_clock_hz /
                                     (2UL * DCDC_PWM_FREQUENCY_HZ);
    const uint32_t sample_delay_ticks =
        (half_pwm_ticks * DCDC_ADC_SAMPLE_PHASE_PERMILLE + 500UL) / 1000UL;

    htim3.Instance = TIM3;
    htim3.Init.Prescaler = 0U;
    htim3.Init.CounterMode = TIM_COUNTERMODE_UP;
    htim3.Init.Period = (timer_clock_hz /
                         DCDC_ADC_SAMPLE_FREQUENCY_HZ) - 1UL;
    htim3.Init.ClockDivision = TIM_CLOCKDIVISION_DIV1;
    htim3.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_DISABLE;
    if (HAL_TIM_Base_Init(&htim3) != HAL_OK) {
        s_configured = false;
        return false;
    }

    TIM_ClockConfigTypeDef clock_config = {0};
    clock_config.ClockSource = TIM_CLOCKSOURCE_INTERNAL;
    if (HAL_TIM_ConfigClockSource(&htim3, &clock_config) != HAL_OK ||
        HAL_TIM_OC_Init(&htim3) != HAL_OK) {
        s_configured = false;
        return false;
    }

    TIM_SlaveConfigTypeDef slave_config = {0};
    slave_config.SlaveMode = TIM_SLAVEMODE_RESET;
    slave_config.InputTrigger = TIM_TS_ITR0;
    slave_config.TriggerPolarity = TIM_TRIGGERPOLARITY_NONINVERTED;
    slave_config.TriggerPrescaler = TIM_TRIGGERPRESCALER_DIV1;
    slave_config.TriggerFilter = 0U;
    if (HAL_TIM_SlaveConfigSynchro(&htim3, &slave_config) != HAL_OK) {
        s_configured = false;
        return false;
    }

    TIM_OC_InitTypeDef oc_config = {0};
    oc_config.OCMode = TIM_OCMODE_PWM2;
    oc_config.Pulse = sample_delay_ticks;
    oc_config.OCPolarity = TIM_OCPOLARITY_HIGH;
    oc_config.OCFastMode = TIM_OCFAST_DISABLE;
    if (sample_delay_ticks == 0U ||
        sample_delay_ticks >= htim3.Init.Period ||
        HAL_TIM_OC_ConfigChannel(&htim3, &oc_config, TIM_CHANNEL_1) != HAL_OK) {
        s_configured = false;
        return false;
    }

    TIM_MasterConfigTypeDef master_config = {0};
    master_config.MasterOutputTrigger = TIM_TRGO_OC1REF;
    master_config.MasterSlaveMode = TIM_MASTERSLAVEMODE_ENABLE;
    if (HAL_TIMEx_MasterConfigSynchronization(&htim3, &master_config) !=
        HAL_OK) {
        s_configured = false;
        return false;
    }

    dcdc_voltage_configure_adc();

    hdma_adc1.Instance = DMA1_Channel1;
    hdma_adc1.Init.Direction = DMA_PERIPH_TO_MEMORY;
    hdma_adc1.Init.PeriphInc = DMA_PINC_DISABLE;
    hdma_adc1.Init.MemInc = DMA_MINC_DISABLE;
    hdma_adc1.Init.PeriphDataAlignment = DMA_PDATAALIGN_WORD;
    hdma_adc1.Init.MemDataAlignment = DMA_MDATAALIGN_WORD;
    hdma_adc1.Init.Mode = DMA_CIRCULAR;
    hdma_adc1.Init.Priority = DMA_PRIORITY_HIGH;
    if (HAL_DMA_Init(&hdma_adc1) != HAL_OK) {
        s_configured = false;
        return false;
    }
    __HAL_LINKDMA(&hadc1, DMA_Handle, hdma_adc1);

    HAL_NVIC_SetPriority(DMA1_Channel1_IRQn, 0, 0);
    HAL_NVIC_EnableIRQ(DMA1_Channel1_IRQn);
    dcdc_current_init();

    s_sequence = 0U;
    s_timestamp_us = 0U;
    s_raw_voltage_protection = 0U;
    s_v_filter_sum = 0U;
    s_v_filter_idx = 0U;
    s_v_filter_init = false;
    g_dcdc_dma_error = false;
    g_dcdc_adc_error = false;
    g_dcdc_adc_callback_count = 0U;
    g_dcdc_adc_half_transfer_count = 0U;
    g_dcdc_dma_error_count = 0U;
    g_dcdc_adc_error_count = 0U;
    g_dcdc_last_dma_isr = 0U;
    g_dcdc_last_adc_error = 0U;
    g_dcdc_last_callback_ms = 0U;
    s_running = false;
    s_configured = true;
    return true;
}

/** @brief Start synchronized TIM3-triggered ADC1/ADC2 acquisition. */
bool dcdc_voltage_start(void)
{
    /* PLECS measurement block: enable the Vout feedback acquisition path. */
    if (!s_configured) {
        return false;
    }
    if (s_running) {
        return true;
    }

    dcdc_voltage_configure_adc();

    /* In STM32F1 dual regular-simultaneous mode, the slave must be enabled
     * with software trigger selected and EXTTRIG armed before the master
     * starts DMA. HAL_ADC_Start() recognizes ADC2 as the multimode slave: it
     * enables/arms ADC2 without launching an independent conversion. */
    if (HAL_ADC_Start(&hadc2) != HAL_OK || !dcdc_voltage_adc2_ready()) {
        LOGE("DCDC", "ADC2 start failed sqr3=%lu cr1=0x%08lx cr2=0x%08lx\r\n",
             (unsigned long)ADC2->SQR3,
             (unsigned long)ADC2->CR1,
             (unsigned long)ADC2->CR2);
        (void)HAL_ADC_Stop(&hadc2);
        return false;
    }

    g_bms.adc_dcdc_voltage = 0U;
    s_sequence = 0U;
    s_raw_voltage_protection = 0U;
    s_v_filter_sum = 0U;
    s_v_filter_idx = 0U;
    s_v_filter_init = false;
    dcdc_current_start();
    s_timestamp_us = HAL_GetTick() * 1000UL;
    if (HAL_ADCEx_MultiModeStart_DMA(&hadc1,
                                     s_voltage_buffer,
                                     DCDC_VOLTAGE_DMA_SAMPLE_COUNT) !=
        HAL_OK) {
        LOGE("DCDC", "dual ADC DMA start failed state=0x%08lx error=0x%08lx\r\n",
             (unsigned long)hadc1.State,
             (unsigned long)hadc1.ErrorCode);
        dcdc_current_stop();
        (void)HAL_ADC_Stop(&hadc2);
        return false;
    }
    if (HAL_TIM_OC_Start(&htim3, TIM_CHANNEL_1) != HAL_OK) {
        LOGE("DCDC", "TIM3 ADC trigger start failed\r\n");
        (void)HAL_ADCEx_MultiModeStop_DMA(&hadc1);
        (void)HAL_ADC_Stop(&hadc2);
        dcdc_current_stop();
        return false;
    }
    s_running = true;
    return true;
}

/** @brief Stop PA6 acquisition before ADC1 is handed to BLC. */
void dcdc_voltage_stop(void)
{
    /* PLECS measurement block: disable Vout acquisition before BLC route
     * ownership is granted to ADC1. */
    if (!s_running) {
        return;
    }
    (void)HAL_ADCEx_MultiModeStop_DMA(&hadc1);
    /* MultiModeStop uses an internal temporary slave handle. Reset the real
     * hadc2 state as well so the next start does not inherit REG_BUSY. */
    (void)HAL_ADC_Stop(&hadc2);
    dcdc_current_stop();
    (void)HAL_TIM_OC_Stop(&htim3, TIM_CHANNEL_1);
    s_running = false;
    dcdc_voltage_restore_adc_software();
}

/** @brief Read the latest sequence-stamped PA6 voltage sample. */
bool dcdc_voltage_get_sample(DCDC_VoltageSample_t *sample)
{
    /* Output of the PLECS Vout sensor block, already converted to mV and
     * tagged with sequence/timestamp for stale-sample protection. */
    if (sample == NULL) {
        return false;
    }
    *sample = (DCDC_VoltageSample_t){0};
    if (!s_running || s_sequence == 0U) {
        return false;
    }
    sample->raw = g_bms.adc_dcdc_voltage;
    sample->voltage_mv = DCDC_ConvertPa6ToVoutMv(sample->raw,
                                                 adc_get_vdd_uv());
    sample->sequence = s_sequence;
    sample->timestamp_us = s_timestamp_us;
    sample->valid = true;
    return true;
}

uint16_t dcdc_voltage_get_raw_fast(void)
{
    return s_running ? g_bms.adc_dcdc_voltage : 0U;
}

uint16_t dcdc_voltage_get_raw_protection_fast(void)
{
    return s_running ? s_raw_voltage_protection : 0U;
}

bool dcdc_voltage_get_diagnostics(DCDC_AdcDiagnostics_t *diagnostics)
{
    if (diagnostics == NULL) {
        return false;
    }
    diagnostics->callback_count = g_dcdc_adc_callback_count;
    diagnostics->half_transfer_count = g_dcdc_adc_half_transfer_count;
    diagnostics->dma_error_count = g_dcdc_dma_error_count;
    diagnostics->adc_error_count = g_dcdc_adc_error_count;
    diagnostics->last_callback_ms = g_dcdc_last_callback_ms;
    diagnostics->last_dma_isr = g_dcdc_last_dma_isr;
    diagnostics->last_adc_error = g_dcdc_last_adc_error;
    diagnostics->sequence = s_sequence;
    diagnostics->raw_voltage_protection = s_raw_voltage_protection;
    DCDC_PowerGetControlTickCounts(&diagnostics->current_tick_count,
                                   &diagnostics->voltage_tick_count);
    return true;
}
