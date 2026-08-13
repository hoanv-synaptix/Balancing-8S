#include "adc.h"
#include "main.h"
#include "bms_data.h"
#include "logger.h"
#include "stm32f103xb.h"
#include "dcdc_voltage.h"

#include <string.h>

extern ADC_HandleTypeDef hadc1;
extern ADC_HandleTypeDef hadc2;
extern DMA_HandleTypeDef hdma_adc1;

#define ADC1_NUM_CHANNELS  2
#define ADC_NTC_MUX_CHANNEL  4U
#define ADC_NTC_MUX_SAMPLE_COUNT  16U
#define ADC_NTC_MUX_FILTER_SHIFT  3U

/* ADC1 DMA scan: non-MUX channels only (no MUX routing during this scan).
 *   index 0 = IN6 (PA6) â†’ DCDC voltage
 *   index 1 = IN4 (PA4) â†’ external NTC MUX COM */
static const uint8_t adc1_channels[ADC1_NUM_CHANNELS] = {
    6,   /* PA6 - DCDC voltage */
    4    /* PA4 - external NTC MUX COM */
};

typedef enum {
    NTC_ACQ_IDLE = 0,
    NTC_ACQ_SETTLING,
    NTC_ACQ_CONVERTING
} ntc_acq_state_t;

typedef struct {
    ntc_acq_state_t state;
    uint8_t mux_y;
    uint8_t sample_count;
    uint32_t sum;
    uint32_t deadline_ms;
    uint16_t filtered[8];
    bool filtered_valid[8];
} ntc_acq_context_t;

static ntc_acq_context_t s_ntc_acq;

/* Handles are defined in Core/Src/main.c and shared by ADC ownership paths. */
extern ADC_HandleTypeDef hadc1;
extern ADC_HandleTypeDef hadc2;
extern DMA_HandleTypeDef hdma_adc1;

/* VDD in microvolts â€” derived from VREFINT calibration at init. */
static uint32_t g_adc_vdd_uv = ADC_VDD_DEFAULT_UV;
static uint32_t g_adc_vrefint_raw = 0U;
static bool g_adc_vdda_valid = false;
static volatile bool s_injected_adc_busy;

/* MUX settling delay after switch before ADC conversion (microseconds).
 * Spec: V_CELL rate = 10ms. Settling = 150Î¼s gives plenty of margin. */
#define ADC_MUX_SETTLE_US  500
#define ADC_NTC_SETTLE_MS  1U
#define ADC_NTC_CONVERSION_TIMEOUT_MS  2U

/* Blocking delay in microseconds using DWT cycle counter. */
static void delay_us(uint32_t us) {
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CYCCNT = 0;
    DWT->CTRL  |= DWT_CTRL_CYCCNTENA_Msk;
    uint32_t start = DWT->CYCCNT;
    uint32_t ticks = us * (HAL_RCC_GetHCLKFreq() / 1000000UL);
    while ((DWT->CYCCNT - start) < ticks) { /* spin */ }
}

/* Return ADC1 to the ownership mode used by BLC cell measurements.
 *
 * DCDC uses ADC1 as the master of a regular-simultaneous ADC1/ADC2 stream
 * with TIM3 triggering and DMA enabled.  Stopping that stream does not make
 * the peripheral contractually single-shot again: the DMA, dual-mode and
 * external-trigger bits are peripheral state, not just HAL state.  Clear
 * them at the ownership boundary so a later HAL_ADC_Start() cannot inherit
 * the DCDC acquisition mode.
 */
static void adc1_prepare_single_conversion(void)
{
    (void)HAL_ADCEx_MultiModeStop_DMA(&hadc1);
    (void)HAL_ADC_Stop_DMA(&hadc1);
    (void)HAL_ADC_Stop(&hadc1);
    (void)HAL_ADC_Stop(&hadc2);

    ADC1->CR2 &= ~(ADC_CR2_DMA | ADC_CR2_EXTSEL | ADC_CR2_EXTTRIG |
                   ADC_CR2_CONT | ADC_CR2_SWSTART);
    ADC2->CR2 &= ~(ADC_CR2_EXTSEL | ADC_CR2_EXTTRIG |
                   ADC_CR2_CONT | ADC_CR2_SWSTART);
    ADC1->CR1 &= ~(ADC_CR1_DUALMOD | ADC_CR1_SCAN);
    ADC1->SQR1 = 0u;
    ADC1->SQR2 = 0u;
    ADC1->SQR3 = 0u;
    ADC1->SR = 0u;
    ADC2->SR = 0u;
}

static bool adc1_single_read_checked(uint8_t channel, uint16_t *value)
{
    ADC_ChannelConfTypeDef config = {0};

    if (value == NULL) {
        return false;
    }

    adc1_prepare_single_conversion();

    config.Channel = channel;
    config.Rank = ADC_REGULAR_RANK_1;
    config.SamplingTime = ADC_SAMPLETIME_239CYCLES_5;
    if (HAL_ADC_ConfigChannel(&hadc1, &config) != HAL_OK) {
        LOGE("ADC", "cell channel config failed ch=%u\r\n", (unsigned)channel);
        return false;
    }

    /* Force one conversion although CubeMX configured a multi-channel scan. */
    ADC1->CR1 &= ~ADC_CR1_SCAN;
    ADC1->SQR1 = 0u;
    ADC1->SQR3 = channel;

    /* On STM32F1, HAL_ADC_Start() launches a software conversion through
     * SWSTART only when the regular external-trigger gate is enabled.  Keep
     * the trigger source selected as software, but explicitly arm EXTTRIG;
     * otherwise HAL can return HAL_OK while SR.EOC never becomes set. */
    ADC1->CR2 |= ADC_CR2_EXTTRIG;

    if (HAL_ADC_Start(&hadc1) != HAL_OK) {
        LOGE("ADC", "cell conversion start failed ch=%u CR1=0x%08lx "
             "CR2=0x%08lx SQR3=0x%08lx\r\n",
             (unsigned)channel,
             (unsigned long)ADC1->CR1,
             (unsigned long)ADC1->CR2,
             (unsigned long)ADC1->SQR3);
        return false;
    }
    if (HAL_ADC_PollForConversion(&hadc1, 5u) != HAL_OK) {
        (void)HAL_ADC_Stop(&hadc1);
        LOGE("ADC", "cell conversion timeout ch=%u SR=0x%08lx "
             "CR1=0x%08lx CR2=0x%08lx SQR3=0x%08lx\r\n",
             (unsigned)channel,
             (unsigned long)ADC1->SR,
             (unsigned long)ADC1->CR1,
             (unsigned long)ADC1->CR2,
             (unsigned long)ADC1->SQR3);
        return false;
    }

    *value = (uint16_t)HAL_ADC_GetValue(&hadc1);
    (void)HAL_ADC_Stop(&hadc1);
    return true;
}

bool ADC_InjectedReadChannel(uint32_t channel, uint16_t *raw_value)
{
    ADC_InjectionConfTypeDef injected = {0};
    if (raw_value == NULL || s_injected_adc_busy) {
        return false;
    }
    s_injected_adc_busy = true;

    /* ADC1 regular DMA owns PA6/ADC2 feedback while DCDC is running. The
     * injected group has its own result register and never changes that
     * regular sequence. Channel changes are serialized by this synchronous
     * transaction; callers never touch injected ADC registers directly. */
    injected.InjectedChannel = channel;
    injected.InjectedRank = ADC_INJECTED_RANK_1;
    injected.InjectedSamplingTime = ADC_SAMPLETIME_239CYCLES_5;
    injected.InjectedOffset = 0U;
    injected.InjectedNbrOfConversion = 1U;
    injected.InjectedDiscontinuousConvMode = DISABLE;
    injected.AutoInjectedConv = DISABLE;
    injected.ExternalTrigInjecConv = ADC_INJECTED_SOFTWARE_START;
    if (HAL_ADCEx_InjectedConfigChannel(&hadc1, &injected) != HAL_OK) {
        s_injected_adc_busy = false;
        return false;
    }
    if (HAL_ADCEx_InjectedStart(&hadc1) != HAL_OK ||
        HAL_ADCEx_InjectedPollForConversion(&hadc1, 1U) != HAL_OK) {
        (void)HAL_ADCEx_InjectedStop(&hadc1);
        s_injected_adc_busy = false;
        return false;
    }
    *raw_value = (uint16_t)HAL_ADCEx_InjectedGetValue(
        &hadc1, ADC_INJECTED_RANK_1);
    (void)HAL_ADCEx_InjectedStop(&hadc1);
    s_injected_adc_busy = false;
    return true;
}

bool ADC_VrcInjectedRead(uint16_t *raw_value)
{
    return ADC_InjectedReadChannel(ADC_CHANNEL_9, raw_value);
}

static uint16_t adc1_single_read(uint8_t channel) {
    uint16_t value = 0u;
    (void)adc1_single_read_checked(channel, &value);
    return value;
}

/* File-scope handles â€” defined in main.c, externed here */
extern ADC_HandleTypeDef hadc1;
extern ADC_HandleTypeDef hadc2;
extern DMA_HandleTypeDef hdma_adc1;

void MX_ADC1_Init(void) {
    __HAL_RCC_ADC1_CLK_ENABLE();

    hadc1.Instance = ADC1;
    hadc1.Init.ExternalTrigConv = ADC_SOFTWARE_START;
    hadc1.Init.DataAlign = ADC_DATAALIGN_RIGHT;
    hadc1.Init.ScanConvMode = ADC_SCAN_ENABLE;
    hadc1.Init.ContinuousConvMode = DISABLE;
    hadc1.Init.NbrOfConversion = ADC1_NUM_CHANNELS;
    if (HAL_ADC_Init(&hadc1) != HAL_OK) { while (1); }

    /* ADC1 sample time: 13.5 cycles (fast accurate sampling). */
    for (int i = 0; i < ADC1_NUM_CHANNELS; i++) {
        ADC_ChannelConfTypeDef sConfig = {0};
        sConfig.Channel = adc1_channels[i];
        sConfig.Rank = i + 1;
        sConfig.SamplingTime = ADC_SAMPLETIME_13CYCLES_5;
        if (HAL_ADC_ConfigChannel(&hadc1, &sConfig) != HAL_OK) { while (1); }
    }
}

void MX_ADC2_Init(void) {
    /* ADC2: PA7 (ADC2_IN7) â€” DCDC current sense.
     * ADC2 is the slave of ADC1 in regular-simultaneous DCDC sampling. */
    __HAL_RCC_ADC2_CLK_ENABLE();

    hadc2.Instance = ADC2;
    hadc2.Init.ExternalTrigConv = ADC_SOFTWARE_START;
    hadc2.Init.DataAlign = ADC_DATAALIGN_RIGHT;
    hadc2.Init.ScanConvMode = ADC_SCAN_DISABLE;
    hadc2.Init.ContinuousConvMode = DISABLE;
    hadc2.Init.NbrOfConversion = 1;
    if (HAL_ADC_Init(&hadc2) != HAL_OK) { while (1); }

    ADC_ChannelConfTypeDef sConfig2 = {0};
    sConfig2.Channel = ADC_CHANNEL_7;  /* PA7 = ADC2_IN7 */
    sConfig2.Rank = 1;
    sConfig2.SamplingTime = ADC_SAMPLETIME_13CYCLES_5;
    if (HAL_ADC_ConfigChannel(&hadc2, &sConfig2) != HAL_OK) { while (1); }
}

void MX_ADC1_DMA_Init(void) {
    __HAL_RCC_DMA1_CLK_ENABLE();

    hdma_adc1.Instance = DMA1_Channel1;
    hdma_adc1.Init.Direction = DMA_PERIPH_TO_MEMORY;
    hdma_adc1.Init.PeriphInc = DMA_PINC_DISABLE;
    hdma_adc1.Init.MemInc = DMA_MINC_ENABLE;
    hdma_adc1.Init.PeriphDataAlignment = DMA_PDATAALIGN_HALFWORD;
    hdma_adc1.Init.MemDataAlignment = DMA_MDATAALIGN_HALFWORD;
    hdma_adc1.Init.Mode = DMA_NORMAL;
    hdma_adc1.Init.Priority = DMA_PRIORITY_MEDIUM;
    if (HAL_DMA_Init(&hdma_adc1) != HAL_OK) { while (1); }

    __HAL_LINKDMA(&hadc1, DMA_Handle, hdma_adc1);
}

void adc_init(void) {
    MX_ADC1_Init();
    MX_ADC2_Init();
    MX_ADC1_DMA_Init();

    /* 1. HAL ADC Calibration â€” correct hardware offset error.
     * Must be called after init but before any conversion.
     * Calibration prereq: ADC must be disabled (handled by HAL). */
    if (HAL_ADCEx_Calibration_Start(&hadc1) != HAL_OK) {
        /* Calibration failure â€” continue but accuracy may be degraded */
    }
    if (HAL_ADCEx_Calibration_Start(&hadc2) != HAL_OK) {
        /* Calibration failure â€” continue but accuracy may be degraded */
    }

    ADC_InjectionConfTypeDef injected = {0};
    injected.InjectedChannel = ADC_CHANNEL_9;
    injected.InjectedRank = ADC_INJECTED_RANK_1;
    injected.InjectedSamplingTime = ADC_SAMPLETIME_239CYCLES_5;
    injected.InjectedOffset = 0U;
    injected.InjectedNbrOfConversion = 1U;
    injected.InjectedDiscontinuousConvMode = DISABLE;
    injected.AutoInjectedConv = DISABLE;
    injected.ExternalTrigInjecConv = ADC_INJECTED_SOFTWARE_START;
    if (HAL_ADCEx_InjectedConfigChannel(&hadc1, &injected) != HAL_OK) {
        LOGE("ADC", "VRC injected channel config failed\r\n");
    }

    /* 2. VDD Calibration â€” measure actual VDD via internal 1.2V reference.
     * On STM32F1, VREFINT is channel 17 on ADC1 only.
     * Formula: VDD_actual = VREFINT Ã— 4095 / VREFINT_raw */
    uint32_t vrefint_raw = adc_read_vrefint();
    g_adc_vrefint_raw = vrefint_raw;
    if (vrefint_raw > 0U) {
        const uint32_t reconstructed_vdda_uv =
            DCDC_ConvertVrefToVddaUv((uint16_t)vrefint_raw);
        const uint32_t calculated_vdda_uv =
            (uint32_t)(((uint64_t)reconstructed_vdda_uv *
                        DCDC_ADC_VDDA_CALIBRATION_NUM) /
                       DCDC_ADC_VDDA_CALIBRATION_DEN);
        if (calculated_vdda_uv >= ADC_VDDA_MIN_UV &&
            calculated_vdda_uv <= ADC_VDDA_MAX_UV) {
            g_adc_vdd_uv = calculated_vdda_uv;
            g_adc_vdda_valid = true;
            LOGI("ADC", "VDDA reconstructed=%lumV calibrated=%lumV "
                 "cal=%lu/%lu\r\n",
                 (unsigned long)(reconstructed_vdda_uv / 1000UL),
                 (unsigned long)(calculated_vdda_uv / 1000UL),
                 (unsigned long)DCDC_ADC_VDDA_CALIBRATION_NUM,
                 (unsigned long)DCDC_ADC_VDDA_CALIBRATION_DEN);
        } else {
            g_adc_vdd_uv = ADC_VDD_DEFAULT_UV;
            g_adc_vdda_valid = false;
            LOGE("ADC", "invalid VREFINT raw=%lu calculated_vdda=%lumV\r\n",
                 (unsigned long)vrefint_raw,
                 (unsigned long)(calculated_vdda_uv / 1000UL));
        }
    } else {
        g_adc_vdd_uv = ADC_VDD_DEFAULT_UV;
        g_adc_vdda_valid = false;
        LOGE("ADC", "VREFINT conversion unavailable; VDDA invalid\r\n");
    }
}

/* Read VREFINT channel (ADC1 channel 17) â€” returns raw 12-bit ADC value.
 * Must not be called while DMA scan is active. */
uint32_t adc_read_vrefint(void) {
    enum { VREF_DUMMY_COUNT = 4U, VREF_SAMPLE_COUNT = 8U };
    uint32_t sum = 0U;
    uint32_t valid_count = 0U;

    /* VREFINT is an internal source.  Reconfigure ADC1 through HAL for one
     * software-triggered rank instead of inheriting the generated scan/DMA
     * state.  HAL also enables the STM32F1 internal VREFINT path correctly. */
    (void)HAL_ADC_Stop_DMA(&hadc1);
    (void)HAL_ADC_Stop(&hadc1);

    hadc1.Init.ExternalTrigConv = ADC_SOFTWARE_START;
    hadc1.Init.ScanConvMode = ADC_SCAN_DISABLE;
    hadc1.Init.ContinuousConvMode = DISABLE;
    hadc1.Init.NbrOfConversion = 1U;
    if (HAL_ADC_Init(&hadc1) != HAL_OK) {
        LOGE("ADC", "VREFINT ADC re-init failed\r\n");
        return 0U;
    }
    if (HAL_ADCEx_Calibration_Start(&hadc1) != HAL_OK) {
        LOGE("ADC", "VREFINT ADC calibration failed\r\n");
        return 0U;
    }

    ADC_ChannelConfTypeDef config = {0};
    config.Channel = ADC_CHANNEL_VREFINT;
    config.Rank = ADC_REGULAR_RANK_1;
    config.SamplingTime = ADC_SAMPLETIME_239CYCLES_5;
    if (HAL_ADC_ConfigChannel(&hadc1, &config) != HAL_OK) {
        LOGE("ADC", "VREFINT channel configuration failed\r\n");
        return 0U;
    }

    for (uint32_t index = 0U;
         index < (VREF_DUMMY_COUNT + VREF_SAMPLE_COUNT);
         ++index) {
        if (HAL_ADC_Start(&hadc1) != HAL_OK) {
            LOGE("ADC", "VREFINT start failed index=%lu\r\n",
                 (unsigned long)index);
            return 0U;
        }
        if (HAL_ADC_PollForConversion(&hadc1, 10U) != HAL_OK) {
            LOGE("ADC", "VREFINT timeout index=%lu SR=0x%08lx "
                 "CR1=0x%08lx CR2=0x%08lx SQR3=0x%08lx\r\n",
                 (unsigned long)index,
                 (unsigned long)ADC1->SR,
                 (unsigned long)ADC1->CR1,
                 (unsigned long)ADC1->CR2,
                 (unsigned long)ADC1->SQR3);
            (void)HAL_ADC_Stop(&hadc1);
            return 0U;
        }
        const uint32_t raw = HAL_ADC_GetValue(&hadc1);
        (void)HAL_ADC_Stop(&hadc1);
        if (index >= VREF_DUMMY_COUNT) {
            sum += raw;
            ++valid_count;
        }
    }

    if (valid_count == 0U) {
        return 0U;
    }
    return sum / valid_count;
}

/* Get the VDDA reconstructed from the latest VREFINT conversion. */
uint32_t adc_get_vdd_uv(void) {
    return (g_adc_vdd_uv != 0U) ? g_adc_vdd_uv : ADC_VDD_DEFAULT_UV;
}

uint32_t adc_get_vrefint_raw(void) {
    return g_adc_vrefint_raw;
}

bool adc_is_vdda_valid(void) {
    return g_adc_vdda_valid;
}

static void adc_ntc_configure_single_channel(void) {
    ADC1->CR2 &= ~(ADC_CR2_CONT | ADC_CR2_EXTTRIG |
                   ADC_CR2_EXTSEL | ADC_CR2_SWSTART);
    ADC1->CR1 &= ~ADC_CR1_SCAN;
    ADC1->SQR1 = 0u;
    ADC1->SQR2 = 0u;
    ADC1->SQR3 = ADC_NTC_MUX_CHANNEL;
    ADC1->SMPR2 &= ~(7u << (ADC_NTC_MUX_CHANNEL * 3u));
    ADC1->SMPR2 |= (6u << (ADC_NTC_MUX_CHANNEL * 3u));
    ADC1->CR2 |= ADC_CR2_ADON;
}

static void adc_ntc_disable_mux(void) {
    HAL_GPIO_WritePin(ANSW_nEN_GPIO_Port, ANSW_nEN_Pin, GPIO_PIN_SET);
}

static bool adc_ntc_deadline_reached(uint32_t now_ms, uint32_t deadline_ms) {
    return ((int32_t)(now_ms - deadline_ms) >= 0);
}

bool adc_ntc_mux_init(void) {
    memset(&s_ntc_acq, 0, sizeof(s_ntc_acq));
    s_ntc_acq.state = NTC_ACQ_IDLE;
    adc_ntc_disable_mux();
    if (HAL_ADCEx_Calibration_Start(&hadc1) != HAL_OK) {
        return false;
    }
    adc_ntc_configure_single_channel();
    return true;
}

bool adc_ntc_mux_start(uint8_t mux_y) {
    if ((mux_y >= 8u) || (s_ntc_acq.state != NTC_ACQ_IDLE)) {
        return false;
    }

    /* Change the 4051 address while disabled, then enable the selected path. */
    adc_ntc_disable_mux();
    HAL_GPIO_WritePin(ANSW_A_IO_GPIO_Port, ANSW_A_IO_Pin,
                      (mux_y & 0x01u) ? GPIO_PIN_SET : GPIO_PIN_RESET);
    HAL_GPIO_WritePin(ANSW_B_IO_GPIO_Port, ANSW_B_IO_Pin,
                      (mux_y & 0x02u) ? GPIO_PIN_SET : GPIO_PIN_RESET);
    HAL_GPIO_WritePin(ANSW_C_IO_GPIO_Port, ANSW_C_IO_Pin,
                      (mux_y & 0x04u) ? GPIO_PIN_SET : GPIO_PIN_RESET);
    HAL_GPIO_WritePin(ANSW_nEN_GPIO_Port, ANSW_nEN_Pin, GPIO_PIN_RESET);

    s_ntc_acq.mux_y = mux_y;
    s_ntc_acq.sample_count = 0u;
    s_ntc_acq.sum = 0u;
    s_ntc_acq.deadline_ms = HAL_GetTick() + ADC_NTC_SETTLE_MS;
    s_ntc_acq.state = NTC_ACQ_SETTLING;
    return true;
}

bool adc_ntc_mux_is_busy(void) {
    return s_ntc_acq.state != NTC_ACQ_IDLE;
}

adc_ntc_mux_status_t adc_ntc_mux_process(uint16_t *raw_filtered) {
    if (raw_filtered == NULL) {
        return ADC_NTC_MUX_ERROR;
    }

    const uint32_t now_ms = HAL_GetTick();
    if (s_ntc_acq.state == NTC_ACQ_IDLE) {
        return ADC_NTC_MUX_IDLE;
    }

    if ((s_ntc_acq.state == NTC_ACQ_SETTLING) &&
        adc_ntc_deadline_reached(now_ms, s_ntc_acq.deadline_ms)) {
        ADC1->SR &= ~ADC_SR_EOC;
        /* STM32F1 requires EXTTRIG together with SWSTART for a software
         * regular conversion. */
        ADC1->CR2 |= ADC_CR2_EXTTRIG | ADC_CR2_SWSTART;
        s_ntc_acq.deadline_ms = now_ms + ADC_NTC_CONVERSION_TIMEOUT_MS;
        s_ntc_acq.state = NTC_ACQ_CONVERTING;
    }

    if (s_ntc_acq.state != NTC_ACQ_CONVERTING) {
        return ADC_NTC_MUX_BUSY;
    }

    if ((ADC1->SR & ADC_SR_EOC) == 0u) {
        if (adc_ntc_deadline_reached(now_ms, s_ntc_acq.deadline_ms)) {
            adc_ntc_disable_mux();
            s_ntc_acq.state = NTC_ACQ_IDLE;
            return ADC_NTC_MUX_ERROR;
        }
        return ADC_NTC_MUX_BUSY;
    }

    s_ntc_acq.sum += (ADC1->DR & ADC_RESOLUTION);
    s_ntc_acq.sample_count++;

    if (s_ntc_acq.sample_count < ADC_NTC_MUX_SAMPLE_COUNT) {
        ADC1->SR &= ~ADC_SR_EOC;
        ADC1->CR2 |= ADC_CR2_EXTTRIG | ADC_CR2_SWSTART;
        s_ntc_acq.deadline_ms = now_ms + ADC_NTC_CONVERSION_TIMEOUT_MS;
        return ADC_NTC_MUX_BUSY;
    }

    const uint16_t avg = (uint16_t)(s_ntc_acq.sum / ADC_NTC_MUX_SAMPLE_COUNT);
    uint16_t filtered = avg;
    if (s_ntc_acq.filtered_valid[s_ntc_acq.mux_y]) {
        const int32_t delta = (int32_t)avg -
                              (int32_t)s_ntc_acq.filtered[s_ntc_acq.mux_y];
        filtered = (uint16_t)((int32_t)s_ntc_acq.filtered[s_ntc_acq.mux_y] +
                              (delta >> ADC_NTC_MUX_FILTER_SHIFT));
    } else {
        s_ntc_acq.filtered_valid[s_ntc_acq.mux_y] = true;
    }

    s_ntc_acq.filtered[s_ntc_acq.mux_y] = filtered;
    *raw_filtered = filtered;
    adc_ntc_disable_mux();
    s_ntc_acq.state = NTC_ACQ_IDLE;
    return ADC_NTC_MUX_READY;
}

bool adc_read_ntc_mux_filtered(uint8_t mux_y, uint16_t *raw_filtered) {
    static uint16_t filtered[8];
    static bool initialized[8];

    if ((mux_y >= 8u) || (raw_filtered == NULL)) {
        return false;
    }

    HAL_GPIO_WritePin(ANSW_nEN_GPIO_Port, ANSW_nEN_Pin, GPIO_PIN_RESET);
    HAL_GPIO_WritePin(ANSW_A_IO_GPIO_Port, ANSW_A_IO_Pin,
                      (mux_y & 0x01u) ? GPIO_PIN_SET : GPIO_PIN_RESET);
    HAL_GPIO_WritePin(ANSW_B_IO_GPIO_Port, ANSW_B_IO_Pin,
                      (mux_y & 0x02u) ? GPIO_PIN_SET : GPIO_PIN_RESET);
    HAL_GPIO_WritePin(ANSW_C_IO_GPIO_Port, ANSW_C_IO_Pin,
                      (mux_y & 0x04u) ? GPIO_PIN_SET : GPIO_PIN_RESET);

    delay_us(ADC_MUX_SETTLE_US);

    uint32_t sum = 0u;
    for (uint8_t i = 0u; i < ADC_NTC_MUX_SAMPLE_COUNT; i++) {
        sum += adc1_single_read(ADC_NTC_MUX_CHANNEL);
    }

    const uint16_t avg = (uint16_t)(sum / ADC_NTC_MUX_SAMPLE_COUNT);
    if (!initialized[mux_y]) {
        filtered[mux_y] = avg;
        initialized[mux_y] = true;
    } else {
        const int32_t delta = (int32_t)avg - (int32_t)filtered[mux_y];
        filtered[mux_y] = (uint16_t)((int32_t)filtered[mux_y]
                                     + (delta >> ADC_NTC_MUX_FILTER_SHIFT));
    }

    *raw_filtered = filtered[mux_y];
    HAL_GPIO_WritePin(ANSW_nEN_GPIO_Port, ANSW_nEN_Pin, GPIO_PIN_SET);
    return true;
}

/* Selected-cell acquisition is owned by the BLC control state machine. */

static ADC_CellScanStatus_t s_cell_scan_status = ADC_CELL_IDLE;
static uint8_t s_cell_scan_count;
static uint32_t s_cell_scan_sum;

bool ADC_CellScanStart(void)
{
    if (s_cell_scan_status != ADC_CELL_IDLE) {
        return false;
    }

    s_cell_scan_count = 0u;
    s_cell_scan_sum = 0u;
    s_cell_scan_status = ADC_CELL_CONVERTING;
    return true;
}

ADC_CellScanStatus_t ADC_CellScanProcess(uint16_t *raw_value)
{
    uint16_t sample;

    if (raw_value == NULL) {
        s_cell_scan_status = ADC_CELL_ERROR;
        return s_cell_scan_status;
    }
    if (s_cell_scan_status == ADC_CELL_IDLE ||
        s_cell_scan_status == ADC_CELL_COMPLETE ||
        s_cell_scan_status == ADC_CELL_ERROR) {
        return s_cell_scan_status;
    }

    if (!adc1_single_read_checked(DCDC_CELL_ADC_CHANNEL, &sample)) {
        s_cell_scan_status = ADC_CELL_ERROR;
        return s_cell_scan_status;
    }

    s_cell_scan_sum += sample;
    s_cell_scan_count++;
    if (s_cell_scan_count < 8u) {
        return ADC_CELL_CONVERTING;
    }

    *raw_value = (uint16_t)(s_cell_scan_sum / 8u);
    s_cell_scan_status = ADC_CELL_COMPLETE;
    s_cell_scan_status = ADC_CELL_IDLE;
    return ADC_CELL_COMPLETE;
}

void ADC_CellScanAbort(void)
{
    s_cell_scan_count = 0u;
    s_cell_scan_sum = 0u;
    s_cell_scan_status = ADC_CELL_IDLE;
}

bool ADC_CellScanIsBusy(void)
{
    return s_cell_scan_status == ADC_CELL_CONVERTING;
}

bool adc_read_dcdc_feedback_raw(uint16_t *voltage_raw,
                                uint16_t *current_raw)
{
    ADC_ChannelConfTypeDef config = {0};

    if (voltage_raw == NULL || current_raw == NULL) {
        return false;
    }

    /* This path is only valid after dcdc_voltage_stop().  Leave dual mode and
     * use independent software-triggered conversions for the recovery guard. */
    ADC1->CR1 &= ~ADC_CR1_DUALMOD;
    ADC1->CR2 &= ~(ADC_CR2_EXTSEL | ADC_CR2_EXTTRIG);
    ADC2->CR2 &= ~(ADC_CR2_EXTSEL | ADC_CR2_EXTTRIG);

    config.Rank = ADC_REGULAR_RANK_1;
    config.SamplingTime = ADC_SAMPLETIME_239CYCLES_5;

    config.Channel = DCDC_VOLTAGE_ADC_CHANNEL;
    if (HAL_ADC_ConfigChannel(&hadc1, &config) != HAL_OK ||
        HAL_ADC_Start(&hadc1) != HAL_OK ||
        HAL_ADC_PollForConversion(&hadc1, 5U) != HAL_OK) {
        (void)HAL_ADC_Stop(&hadc1);
        return false;
    }
    *voltage_raw = (uint16_t)HAL_ADC_GetValue(&hadc1);
    (void)HAL_ADC_Stop(&hadc1);

    config.Channel = DCDC_CURRENT_ADC_CHANNEL;
    if (HAL_ADC_ConfigChannel(&hadc2, &config) != HAL_OK ||
        HAL_ADC_Start(&hadc2) != HAL_OK ||
        HAL_ADC_PollForConversion(&hadc2, 5U) != HAL_OK) {
        (void)HAL_ADC_Stop(&hadc2);
        return false;
    }
    *current_raw = (uint16_t)HAL_ADC_GetValue(&hadc2);
    (void)HAL_ADC_Stop(&hadc2);
    return true;
}
