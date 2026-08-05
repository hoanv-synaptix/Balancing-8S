#include "dcdc_voltage.h"

#include "main.h"
#include "bms_data.h"
#include "adc.h"
#include "dcdc_config.h"
#include "dcdc_current.h"

extern ADC_HandleTypeDef hadc1;
extern DMA_HandleTypeDef hdma_adc1;
extern TIM_HandleTypeDef htim3;

static uint16_t s_voltage_buffer[DCDC_VOLTAGE_DMA_SAMPLE_COUNT];
static volatile bool s_configured;
static volatile bool s_running;
static volatile uint32_t s_sequence;
static volatile uint32_t s_timestamp_us;

/** @brief Configure ADC1/TIM3 for the PA6 voltage feedback path. */
static void dcdc_voltage_configure_adc(void)
{
    ADC1->CR2 = (ADC1->CR2 & ~(ADC_CR2_EXTSEL | ADC_CR2_EXTTRIG)) |
                (0x2U << 17) |
                (0x1U << 20);
    ADC1->CR1 &= ~(ADC_CR1_SCAN | ADC_CR1_EOSIE);
    ADC1->SQR1 = 0U;
    ADC1->SMPR2 &= ~(7U << (DCDC_VOLTAGE_ADC_CHANNEL * 3U));
    ADC1->SMPR2 |= (6U << (DCDC_VOLTAGE_ADC_CHANNEL * 3U));
}

/** @brief Restore ADC1 software-trigger configuration for BLC ownership. */
static void dcdc_voltage_restore_adc_software(void)
{
    ADC1->CR2 &= ~(ADC_CR2_EXTSEL | ADC_CR2_EXTTRIG);
    ADC1->CR1 &= ~ADC_CR1_EOSIE;
}

/** @brief Publish an ADC1 DMA block only when it belongs to DCDC voltage. */
void HAL_DMAConvCpltCallback(DMA_HandleTypeDef *hdma)
{
    if (hdma != &hdma_adc1) {
        return;
    }

    uint32_t sum = 0U;
    for (uint32_t index = 0U;
         index < DCDC_VOLTAGE_DMA_SAMPLE_COUNT;
         index++) {
        sum += s_voltage_buffer[index];
    }
    g_bms.adc_dcdc_voltage =
        (uint16_t)(sum / DCDC_VOLTAGE_DMA_SAMPLE_COUNT);
    s_sequence++;
    s_timestamp_us = HAL_GetTick() * 1000UL;
}

/** @brief Configure PA6 acquisition without starting the DCDC plant. */
void dcdc_voltage_init(void)
{
    HAL_TIM_Base_Stop(&htim3);

    htim3.Instance = TIM3;
    htim3.Init.Prescaler = 72U - 1U;
    htim3.Init.CounterMode = TIM_COUNTERMODE_UP;
    htim3.Init.Period = 100U - 1U;
    htim3.Init.ClockDivision = TIM_CLOCKDIVISION_DIV1;
    htim3.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_DISABLE;
    if (HAL_TIM_Base_Init(&htim3) != HAL_OK) {
        s_configured = false;
        return;
    }

    TIM_MasterConfigTypeDef master_config = {0};
    master_config.MasterOutputTrigger = TIM_TRGO_UPDATE;
    master_config.MasterSlaveMode = TIM_MASTERSLAVEMODE_ENABLE;
    if (HAL_TIMEx_MasterConfigSynchronization(&htim3, &master_config) !=
        HAL_OK) {
        s_configured = false;
        return;
    }

    dcdc_voltage_configure_adc();

    hdma_adc1.Instance = DMA1_Channel1;
    hdma_adc1.Init.Mode = DMA_CIRCULAR;
    if (HAL_DMA_Init(&hdma_adc1) != HAL_OK) {
        s_configured = false;
        return;
    }
    __HAL_LINKDMA(&hadc1, DMA_Handle, hdma_adc1);

    HAL_NVIC_SetPriority(DMA1_Channel1_IRQn, 5, 0);
    HAL_NVIC_EnableIRQ(DMA1_Channel1_IRQn);
    dcdc_current_init();

    s_sequence = 0U;
    s_timestamp_us = 0U;
    s_running = false;
    s_configured = true;
}

/** @brief Start TIM3-triggered ADC1 acquisition for PA6. */
void dcdc_voltage_start(void)
{
    /* PLECS measurement block: enable the Vout feedback acquisition path. */
    if (!s_configured || s_running) {
        return;
    }
    dcdc_voltage_configure_adc();
    (void)HAL_TIM_Base_Start(&htim3);
    (void)HAL_ADC_Start_DMA(&hadc1,
                           (uint32_t *)s_voltage_buffer,
                           DCDC_VOLTAGE_DMA_SAMPLE_COUNT);
    dcdc_current_start();
    s_running = true;
}

/** @brief Stop PA6 acquisition before ADC1 is handed to BLC. */
void dcdc_voltage_stop(void)
{
    /* PLECS measurement block: disable Vout acquisition before BLC route
     * ownership is granted to ADC1. */
    if (!s_running) {
        return;
    }
    (void)HAL_ADC_Stop_DMA(&hadc1);
    dcdc_current_stop();
    (void)HAL_TIM_Base_Stop(&htim3);
    s_running = false;
    dcdc_voltage_restore_adc_software();
}

/** @brief Read the latest sequence-stamped PA6 voltage sample. */
bool dcdc_voltage_get_sample(DCDC_VoltageSample_t *sample)
{
    /* Output of the PLECS Vout sensor block, already converted to mV and
     * tagged with sequence/timestamp for stale-sample protection. */
    if (sample == NULL || s_sequence == 0U) {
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
