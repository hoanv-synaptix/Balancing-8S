#include "blc_v4_observer.h"

#include "logger.h"
#include <stddef.h>

static BLC_V4_State_t s_state;
static BLC_V4_PulseRecord_t s_record;
static uint32_t s_next_pulse_id;

/* The STM32 printf configuration does not provide a reliable 64-bit
 * conversion. Format the one 64-bit BLC value explicitly, then pass it
 * to the logger as a normal string so the remaining fields keep their ABI
 * alignment and declared types. */
static void format_i64(int64_t value, char *buffer, size_t buffer_size)
{
    char digits[21];
    uint64_t magnitude;
    size_t digit_count = 0U;
    size_t position = 0U;

    if (buffer == NULL || buffer_size == 0U) {
        return;
    }

    if (value < 0) {
        magnitude = (uint64_t)(-(value + 1)) + 1U;
        if (position + 1U < buffer_size) {
            buffer[position++] = '-';
        }
    } else {
        magnitude = (uint64_t)value;
    }

    do {
        digits[digit_count++] = (char)('0' + (magnitude % 10U));
        magnitude /= 10U;
    } while (magnitude != 0U && digit_count < sizeof(digits));

    while (digit_count > 0U && position + 1U < buffer_size) {
        buffer[position++] = digits[--digit_count];
    }
    buffer[position] = '\0';
}

static void log_record(void)
{
    char q_text[24];

    format_i64(s_record.charge.q_mA_us, q_text, sizeof(q_text));
    LOGI("BLCV4", "pulse=%lu cell=%u q_mA_us=%s before=%ld after=%ld "
         "improvement=%ld response_valid=%u flags=0x%08lx\r\n",
         (unsigned long)s_record.pulse_id,
         (unsigned)s_record.target_cell,
         q_text,
         (long)s_record.vcell_before_mv,
         (long)s_record.vcell_after_mv,
         (long)s_record.improvement_mv,
         s_record.response_valid ? 1U : 0U,
         (unsigned long)s_record.learning_flags);
}

static int32_t median_reference(const uint16_t *values,
                                uint8_t valid_mask,
                                uint8_t target_index,
                                bool *valid)
{
    uint16_t sorted[8];
    uint8_t count = 0U;

    if (valid == NULL) {
        return 0;
    }
    *valid = false;
    if (values == NULL || target_index >= 8U) {
        return 0;
    }
    for (uint8_t index = 0U; index < 8U; index++) {
        if (index != target_index &&
            (valid_mask & (uint8_t)(1U << index)) != 0U) {
            sorted[count++] = values[index];
        }
    }
    if (count != 7U) {
        return 0;
    }
    for (uint8_t i = 1U; i < count; i++) {
        uint16_t item = sorted[i];
        uint8_t j = i;
        while (j > 0U && sorted[j - 1U] > item) {
            sorted[j] = sorted[j - 1U];
            j--;
        }
        sorted[j] = item;
    }
    *valid = true;
    return sorted[3];
}

void BLC_V4_Init(void)
{
    s_state = BLC_V4_IDLE;
    s_record = (BLC_V4_PulseRecord_t){0};
    s_next_pulse_id = 0U;
}

bool BLC_V4_Prepare(uint8_t target_cell,
                    const uint16_t *cell_voltage_mv,
                    uint8_t valid_mask,
                    uint32_t scan_generation)
{
    bool reference_valid;
    uint8_t target_index;
    int32_t vref;

    if (target_cell < 1U || target_cell > 8U || cell_voltage_mv == NULL) {
        s_record.learning_flags = BLC_V4_FLAG_SCAN_INVALID;
        s_state = BLC_V4_IDLE;
        return false;
    }
    target_index = (uint8_t)(target_cell - 1U);
    vref = median_reference(cell_voltage_mv, valid_mask,
                            target_index, &reference_valid);
    if (!reference_valid ||
        (valid_mask & (uint8_t)(1U << target_index)) == 0U) {
        s_record.learning_flags = BLC_V4_FLAG_SCAN_INVALID;
        s_state = BLC_V4_IDLE;
        return false;
    }

    s_record = (BLC_V4_PulseRecord_t){0};
    s_record.pulse_id = ++s_next_pulse_id;
    s_record.before_scan_generation = scan_generation;
    s_record.target_cell = target_cell;
    s_record.vref_before_mv = vref;
    s_record.vtarget_locked_mv = vref - (int32_t)BLC_V4_TARGET_MARGIN_MV;
    s_record.vcell_before_mv = cell_voltage_mv[target_index];
    s_record.error_before_mv = s_record.vtarget_locked_mv -
                               s_record.vcell_before_mv;
    s_record.learning_flags = BLC_V4_FLAG_NONE;
    s_state = BLC_V4_PULSE_ARMED;
    return true;
}

void BLC_V4_PulseStart(void)
{
    if (s_state != BLC_V4_PULSE_ARMED) {
        return;
    }
    DCDC_ChargeCaptureBegin();
}

void BLC_V4_PulseStop(void)
{
    if (s_state != BLC_V4_PULSE_ARMED) {
        return;
    }
    DCDC_ChargeCaptureEnd(&s_record.charge);
    s_record.pulse_time_ms = s_record.charge.duration_us / 1000UL;
    if ((s_record.charge.flags & DCDC_CHARGE_CAPTURE_FLAG_REVERSE_CURRENT) != 0U) {
        s_record.learning_flags |= BLC_V4_FLAG_REVERSE_CURRENT;
    }
    if ((s_record.charge.flags & DCDC_CHARGE_CAPTURE_FLAG_DECAY_TIMEOUT) != 0U) {
        s_record.learning_flags |= BLC_V4_FLAG_DECAY_TIMEOUT;
    }
    s_state = BLC_V4_WAIT_POST_SCAN;
}

void BLC_V4_Abort(uint32_t flags)
{
    if (s_state != BLC_V4_IDLE) {
        s_record.learning_flags |= flags;
        DCDC_ChargeCaptureEnd(NULL);
        s_record.response_valid = false;
        s_state = BLC_V4_IDLE;
    }
}

void BLC_V4_MarkInvalid(uint32_t flags)
{
    if (s_state != BLC_V4_IDLE) {
        s_record.learning_flags |= flags;
        s_record.response_valid = false;
    }
}

void BLC_V4_OnScanComplete(const uint16_t *cell_voltage_mv,
                           uint8_t valid_mask,
                           uint32_t scan_generation)
{
    bool reference_valid;
    const uint8_t target_index = (s_record.target_cell > 0U) ?
                                 (uint8_t)(s_record.target_cell - 1U) : 0U;
    const int32_t vref = median_reference(cell_voltage_mv, valid_mask,
                                          target_index, &reference_valid);

    if (s_state != BLC_V4_WAIT_POST_SCAN) {
        return;
    }
    s_record.after_scan_generation = scan_generation;
    if (!reference_valid || cell_voltage_mv == NULL ||
        (valid_mask & (uint8_t)(1U << target_index)) == 0U) {
        s_record.learning_flags |= BLC_V4_FLAG_SCAN_INVALID;
        s_state = BLC_V4_EVALUATE;
        log_record();
        return;
    }
    s_record.vref_after_mv = vref;
    s_record.vcell_after_mv = cell_voltage_mv[target_index];
    s_record.delta_vref_mv = s_record.vref_after_mv -
                             s_record.vref_before_mv;
    s_record.error_after_mv = s_record.vtarget_locked_mv -
                              s_record.vcell_after_mv;
    s_record.improvement_mv = s_record.error_before_mv -
                             s_record.error_after_mv;
    if (s_record.delta_vref_mv > BLC_V4_REFERENCE_SHIFT_MAX_MV ||
        s_record.delta_vref_mv < -BLC_V4_REFERENCE_SHIFT_MAX_MV) {
        s_record.learning_flags |= BLC_V4_FLAG_REFERENCE_SHIFT;
    }
    if (s_record.before_scan_generation >= s_record.after_scan_generation) {
        s_record.learning_flags |= BLC_V4_FLAG_SCAN_INVALID;
    }
    if (s_record.charge.q_mA_us <= 0) {
        s_record.learning_flags |= BLC_V4_FLAG_NON_POSITIVE_Q;
    }
    s_record.response_valid =
        s_record.before_scan_generation < s_record.after_scan_generation &&
        s_record.charge.sample_count != 0U &&
        s_record.charge.q_mA_us > 0 && s_record.learning_flags == 0U;
    s_state = BLC_V4_EVALUATE;
    log_record();
}

const BLC_V4_PulseRecord_t *BLC_V4_GetRecord(void)
{
    return &s_record;
}

BLC_V4_State_t BLC_V4_GetState(void)
{
    return s_state;
}
