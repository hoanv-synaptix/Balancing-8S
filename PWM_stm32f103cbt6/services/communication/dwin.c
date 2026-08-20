#include "dwin.h"

#include "bms_data.h"
#include "blc_control.h"
#include "blc_ir.h"
#include "blc_ntc.h"
#include "blc_service.h"
#include "board_ntc.h"
#include "dcdc_current.h"
#include "dcdc_power.h"
#include "dwin_config.h"
#include "logger.h"
#include "usart.h"

#include <limits.h>
#include <string.h>

#define DWIN_DISPLAY_REFRESH_MS    1000UL
#define DWIN_SOFT_RESET_INTERVAL_MS 43200000UL
#define DWIN_SOFT_RESET_BOOT_WAIT_MS 2000UL
#define DWIN_SYNC_STEP_INTERVAL_MS 100UL
#define DWIN_COLOR_SYNC_INTERVAL_MS 20UL
#define DWIN_SOFT_RESET_RETRY_MAX 3U
#define DWIN_CONFIG_STABLE_TIME_MS 1000UL
#define DWIN_FRAME_MAX        64U
#define DWIN_FRAME_TIMEOUT_MS 30UL

typedef enum
{
    DWIN_SYNC_NORMAL = 0,
    DWIN_SYNC_RESET_SEND,
    DWIN_SYNC_RESET_WAIT_BOOT,
    DWIN_SYNC_SETTINGS,
    DWIN_SYNC_DISPLAY,
    DWIN_SYNC_COLORS
} DWIN_SyncState_t;

#define DWIN_COLOR_NORMAL 0xFFFFU
#define DWIN_COLOR_MAX    0xF800U
#define DWIN_COLOR_MIN    0x07E0U

typedef struct
{
    uint8_t min_mask;
    uint8_t max_mask;
    bool valid;
} DWIN_ExtremaState_t;

static uint16_t s_voltage[8];
static uint32_t s_voltage_generation;
static uint16_t s_temperature[8];
static uint32_t s_temperature_generation;
static uint16_t s_ir[8];
static uint32_t s_ir_generation;
static uint16_t s_overview[4];
static DWIN_ExtremaState_t s_voltage_extrema;
static DWIN_ExtremaState_t s_temperature_extrema;
static DWIN_ExtremaState_t s_ir_extrema;
static DWIN_BlcConfig_t s_config;
static DWIN_BlcConfig_t s_pending_config;
static bool s_runtime_config_pending;
static bool s_config_save_pending;
static uint32_t s_config_stable_deadline_ms;
static bool s_config_deferred_logged;
static bool s_boot_sync_complete;
static DWIN_SyncState_t s_sync_state;
static uint8_t s_sync_step;
static uint32_t s_sync_next_ms;
static uint32_t s_sync_deadline_ms;
static uint8_t s_reset_retry_count;
static uint32_t s_next_soft_reset_ms;
static uint16_t s_pending_vp;
static uint32_t s_pending_ms;
static uint32_t s_next_refresh_ms;
static uint8_t s_frame[DWIN_FRAME_MAX];
static uint8_t s_frame_len;
static uint32_t s_frame_started_ms;
static const uint16_t s_setting_vps[3] = {0x1029U, 0x1030U, 0x1031U};
static const uint16_t s_voltage_color_sp[8] =
    {0x8003U, 0x8013U, 0x8023U, 0x8033U,
     0x8043U, 0x8053U, 0x8063U, 0x8073U};
static const uint16_t s_temperature_color_sp[8] =
    {0x8083U, 0x8093U, 0x80A3U, 0x80B3U,
     0x80C3U, 0x80D3U, 0x80E3U, 0x80F3U};
static const uint16_t s_ir_color_sp[8] =
    {0x8103U, 0x8113U, 0x8123U, 0x8133U,
     0x8143U, 0x8153U, 0x8163U, 0x8173U};

static void update_cache(void);

static uint16_t be16(const uint8_t *p) { return (uint16_t)(((uint16_t)p[0] << 8) | p[1]); }
static uint16_t clamp_word(int32_t value)
{
    if (value <= 0) return 0U;
    return value > 65535 ? 65535U : (uint16_t)value;
}

static bool send_frame(const uint8_t *data, uint8_t length)
{
    const uint16_t sent = usart2_tx(data, length);
    if (sent != length) {
        LOGW("DWIN", "TX failed len=%u sent=%u\r\n",
             (unsigned)length, (unsigned)sent);
        return false;
    }
    return true;
}

void DWIN_WriteWords(uint16_t vp, const uint16_t *data, uint8_t count)
{
    uint8_t frame[3U + 3U + 2U * 8U] = {0};
    if (data == NULL || count == 0U || count > 8U) return;
    /* This DWIN panel expects the byte order A5 5A on RS485. */
    frame[0] = 0xA5U; frame[1] = 0x5AU;
    frame[2] = (uint8_t)(3U + 2U * count);
    frame[3] = 0x82U;
    frame[4] = (uint8_t)(vp >> 8); frame[5] = (uint8_t)vp;
    for (uint8_t i = 0U; i < count; ++i) {
        frame[6U + 2U * i] = (uint8_t)(data[i] >> 8);
        frame[7U + 2U * i] = (uint8_t)data[i];
    }
    (void)send_frame(frame, (uint8_t)(6U + 2U * count));
}

void DWIN_RequestRead(uint16_t vp)
{
    const uint8_t frame[] = {0xA5U, 0x5AU, 0x04U, 0x83U,
                             (uint8_t)(vp >> 8), (uint8_t)vp, 0x01U};
    if (s_sync_state != DWIN_SYNC_NORMAL) return;
    (void)send_frame(frame, sizeof(frame));
    s_pending_vp = vp;
    s_pending_ms = HAL_GetTick();
}

bool DWIN_IsConfigApplied(void)
{
    return s_boot_sync_complete && !s_runtime_config_pending;
}

bool DWIN_IsResyncActive(void)
{
    return s_sync_state != DWIN_SYNC_NORMAL;
}

static void reload_config_from_flash(void)
{
    DWIN_BlcConfig_t flash_config;
    if (DWIN_ConfigLoad(&flash_config)) {
        s_config = flash_config;
        s_pending_config = flash_config;
        LOGI("DWIN", "resync config loaded from flash delta=%u current=%u temp=%u\r\n",
             (unsigned)s_config.delta_voltage_cV,
             (unsigned)s_config.balance_current_cA,
             (unsigned)s_config.overtemperature_c);
    } else {
        LOGW("DWIN", "resync flash config invalid; keeping RAM config\r\n");
    }
}

bool DWIN_RequestSoftReset(void)
{
    if (s_sync_state != DWIN_SYNC_NORMAL || !s_boot_sync_complete) {
        return false;
    }
    reload_config_from_flash();
    s_boot_sync_complete = false;
    s_runtime_config_pending = true;
    s_config_deferred_logged = false;
    s_sync_step = 0U;
    s_reset_retry_count = 0U;
    s_sync_state = DWIN_SYNC_RESET_SEND;
    s_sync_next_ms = HAL_GetTick();
    s_frame_len = 0U;
    s_pending_vp = 0U;
    usart2_flush();
    LOGI("DWIN", "soft reset requested\r\n");
    return true;
}

static bool try_apply_config(void)
{
    DCDC_RuntimeConfig_t dcdc;
    const BLC_Control_t *blc = BLC_Control_GetState();
    bool applied = true;
    if (!s_runtime_config_pending || s_config_save_pending) return false;
    if (blc == NULL || blc->balance_active) {
        return false;
    }
    if (!BLC_Control_SetDeltaThresholdMv((uint32_t)s_pending_config.delta_voltage_cV * 10U)) {
        applied = false;
    }
    if (!board_ntc_set_max_temperature_x10(
            (uint32_t)s_pending_config.overtemperature_c * 10U)) {
        applied = false;
    }
    if (!DCDC_PowerGetConfig(&dcdc)) {
        applied = false;
    } else {
        dcdc.current_max_ma = (int32_t)s_pending_config.balance_current_cA * 10;
        dcdc.current_setpoint_ma = dcdc.current_max_ma;
        if (!DCDC_PowerSetConfig(&dcdc)) {
            applied = false;
        }
    }
    if (applied) {
        s_runtime_config_pending = false;
        s_config_deferred_logged = false;
        LOGI("DWIN", "config applied delta=%u current=%u temp=%u\r\n",
             (unsigned)s_pending_config.delta_voltage_cV,
             (unsigned)s_pending_config.balance_current_cA,
             (unsigned)s_pending_config.overtemperature_c);
    } else {
        if (!s_config_deferred_logged) {
            LOGI("DWIN", "config apply deferred: system busy\r\n");
            s_config_deferred_logged = true;
        }
    }
    return applied;
}

static bool config_value_valid(const DWIN_BlcConfig_t *config)
{
    return config != NULL &&
           config->delta_voltage_cV >= DWIN_CONFIG_DELTA_MIN_CV &&
           config->delta_voltage_cV <= DWIN_CONFIG_DELTA_MAX_CV &&
           config->balance_current_cA >= DWIN_CONFIG_CURRENT_MIN_CA &&
           config->balance_current_cA <= DWIN_CONFIG_CURRENT_MAX_CA &&
           config->overtemperature_c >= DWIN_CONFIG_TEMP_MIN_C &&
           config->overtemperature_c <= DWIN_CONFIG_TEMP_MAX_C;
}

static void write_color(uint16_t sp, uint16_t color)
{
    DWIN_WriteWords(sp, &color, 1U);
}

static void calculate_extrema(const int32_t values[8],
                              uint8_t *min_mask,
                              uint8_t *max_mask)
{
    int32_t min_value = values[0];
    int32_t max_value = values[0];
    uint8_t min_bits = 1U;
    uint8_t max_bits = 1U;

    for (uint8_t i = 1U; i < 8U; ++i) {
        if (values[i] < min_value) {
            min_value = values[i];
            min_bits = (uint8_t)(1U << i);
        } else if (values[i] == min_value) {
            min_bits |= (uint8_t)(1U << i);
        }
        if (values[i] > max_value) {
            max_value = values[i];
            max_bits = (uint8_t)(1U << i);
        } else if (values[i] == max_value) {
            max_bits |= (uint8_t)(1U << i);
        }
    }

    if (min_value == max_value) {
        min_bits = 0U;
        max_bits = 0U;
    }
    *min_mask = min_bits;
    *max_mask = max_bits;
}

static void update_extrema_colors(const uint16_t color_sp[8],
                                  DWIN_ExtremaState_t *state,
                                  const int32_t values[8])
{
    uint8_t new_min_mask;
    uint8_t new_max_mask;
    const bool send = s_sync_state == DWIN_SYNC_NORMAL;

    calculate_extrema(values, &new_min_mask, &new_max_mask);
    if (state->valid && state->min_mask == new_min_mask &&
        state->max_mask == new_max_mask) {
        return;
    }

    if (send) {
        const uint8_t old_colored =
            (uint8_t)(state->min_mask | state->max_mask);
        for (uint8_t i = 0U; i < 8U; ++i) {
            const uint8_t bit = (uint8_t)(1U << i);
            const uint16_t old_color =
                (state->max_mask & bit) != 0U ? DWIN_COLOR_MAX :
                ((state->min_mask & bit) != 0U ? DWIN_COLOR_MIN :
                                                 DWIN_COLOR_NORMAL);
            const uint16_t new_color =
                (new_max_mask & bit) != 0U ? DWIN_COLOR_MAX :
                ((new_min_mask & bit) != 0U ? DWIN_COLOR_MIN :
                                              DWIN_COLOR_NORMAL);
            if ((old_colored & bit) != 0U && old_color != new_color) {
                write_color(color_sp[i], DWIN_COLOR_NORMAL);
            }
        }
        for (uint8_t i = 0U; i < 8U; ++i) {
            const uint8_t bit = (uint8_t)(1U << i);
            if ((new_max_mask & bit) != 0U) {
                write_color(color_sp[i], DWIN_COLOR_MAX);
            } else if ((new_min_mask & bit) != 0U) {
                write_color(color_sp[i], DWIN_COLOR_MIN);
            }
        }
    }
    state->min_mask = new_min_mask;
    state->max_mask = new_max_mask;
    state->valid = true;
}

static void sync_all_extrema_colors(const uint16_t color_sp[8],
                                    const DWIN_ExtremaState_t *state)
{
    if (!state->valid) return;
    for (uint8_t i = 0U; i < 8U; ++i) {
        const uint8_t bit = (uint8_t)(1U << i);
        if ((state->max_mask & bit) != 0U) {
            write_color(color_sp[i], DWIN_COLOR_MAX);
        } else if ((state->min_mask & bit) != 0U) {
            write_color(color_sp[i], DWIN_COLOR_MIN);
        }
    }
}

static void apply_event_setting(uint16_t vp, uint16_t value)
{
    DWIN_BlcConfig_t next = s_config;
    if (vp == 0x1029U) next.delta_voltage_cV = value;
    else if (vp == 0x1030U) next.balance_current_cA = value;
    else if (vp == 0x1031U) next.overtemperature_c = value;
    else return;

    if (!config_value_valid(&next)) {
        LOGW("DWIN", "setting invalid vp=0x%04x value=%u\r\n",
             (unsigned)vp, (unsigned)value);
        return;
    }
    if (next.delta_voltage_cV == s_config.delta_voltage_cV &&
        next.balance_current_cA == s_config.balance_current_cA &&
        next.overtemperature_c == s_config.overtemperature_c) return;

    s_config = next;
    s_pending_config = next;
    s_runtime_config_pending = true;
    s_config_save_pending = true;
    s_config_stable_deadline_ms = HAL_GetTick() +
                                  DWIN_CONFIG_STABLE_TIME_MS;
    s_config_deferred_logged = false;
    LOGI("DWIN", "runtime setting changed vp=0x%04x value=%u; "
         "save after 3s stable\r\n", (unsigned)vp, (unsigned)value);
}

static bool config_save_safe(void)
{
    const BLC_Control_t *blc = BLC_Control_GetState();
    const BLC_HandleTypeDef *route = BLC_Service_GetHandle();
    DCDC_PowerStatus_t dcdc = {0};

    return blc != NULL && !blc->balance_active &&
           blc->state == BLC_CONTROL_MEAS_IDLE &&
           route != NULL && BLC_GetOwner(route) == BLC_OWNER_NONE &&
           BLC_IsIdle(route) && !route->timed_sequence_active &&
           DCDC_PowerGetStatus(&dcdc) && dcdc.state == DCDC_STATE_IDLE;
}

static void process_pending_config_save(uint32_t now_ms)
{
    if (!s_config_save_pending ||
        (int32_t)(now_ms - s_config_stable_deadline_ms) < 0) {
        return;
    }
    if (!config_save_safe()) {
        return;
    }
    if (!DWIN_ConfigSave(&s_pending_config)) {
        LOGW("DWIN", "setting save failed; retry pending\r\n");
        return;
    }
    s_config_save_pending = false;
    LOGI("DWIN", "setting saved after 3s stable\r\n");
}

static void sync_settings_step(uint32_t now_ms)
{
    uint16_t value;
    const uint16_t vp = s_setting_vps[s_sync_step];

    if ((int32_t)(now_ms - s_sync_next_ms) < 0) return;
    if (vp == 0x1029U) value = s_config.delta_voltage_cV;
    else if (vp == 0x1030U) value = s_config.balance_current_cA;
    else value = s_config.overtemperature_c;
    DWIN_WriteWords(vp, &value, 1U);
    LOGI("DWIN", "sync setting vp=0x%04x value=%u\r\n",
         (unsigned)vp, (unsigned)value);
    ++s_sync_step;
    s_sync_next_ms = now_ms + DWIN_SYNC_STEP_INTERVAL_MS;
    if (s_sync_step >= 3U) {
        s_sync_step = 0U;
        s_sync_state = DWIN_SYNC_DISPLAY;
        LOGI("DWIN", "sync display start\r\n");
    }
}

static void sync_display_step(uint32_t now_ms)
{
    if ((int32_t)(now_ms - s_sync_next_ms) < 0) return;
    update_cache();
    if (s_sync_step == 0U) DWIN_WriteWords(0x1000U, s_overview, 4U);
    else if (s_sync_step == 1U) DWIN_WriteWords(0x1004U, s_voltage, 8U);
    else if (s_sync_step == 2U) DWIN_WriteWords(0x1012U, s_temperature, 8U);
    else DWIN_WriteWords(0x1021U, s_ir, 8U);
    ++s_sync_step;
    s_sync_next_ms = now_ms + DWIN_SYNC_STEP_INTERVAL_MS;
    if (s_sync_step >= 4U) {
        s_sync_step = 0U;
        s_sync_state = DWIN_SYNC_COLORS;
        s_sync_next_ms = now_ms;
        LOGI("DWIN", "sync colors start\r\n");
    }
}

static void sync_colors_step(uint32_t now_ms)
{
    const uint16_t *color_sp;

    if ((int32_t)(now_ms - s_sync_next_ms) < 0) return;
    if (s_sync_step < 8U) {
        color_sp = s_voltage_color_sp;
        write_color(color_sp[s_sync_step], DWIN_COLOR_NORMAL);
    } else if (s_sync_step < 16U) {
        color_sp = s_temperature_color_sp;
        write_color(color_sp[s_sync_step - 8U], DWIN_COLOR_NORMAL);
    } else if (s_sync_step < 24U) {
        color_sp = s_ir_color_sp;
        write_color(color_sp[s_sync_step - 16U], DWIN_COLOR_NORMAL);
    } else {
        sync_all_extrema_colors(s_voltage_color_sp, &s_voltage_extrema);
        sync_all_extrema_colors(s_temperature_color_sp,
                                &s_temperature_extrema);
        sync_all_extrema_colors(s_ir_color_sp, &s_ir_extrema);
        s_sync_state = DWIN_SYNC_NORMAL;
        s_boot_sync_complete = true;
        s_next_soft_reset_ms = now_ms + DWIN_SOFT_RESET_INTERVAL_MS;
        s_next_refresh_ms = now_ms + DWIN_DISPLAY_REFRESH_MS;
        LOGI("DWIN", "resync complete\r\n");
        return;
    }
    ++s_sync_step;
    s_sync_next_ms = now_ms + DWIN_COLOR_SYNC_INTERVAL_MS;
}

static void sync_process(uint32_t now_ms)
{
    static const uint8_t reset_frame[] =
        {0xA5U, 0x5AU, 0x07U, 0x82U, 0x00U, 0x04U,
         0x55U, 0xAAU, 0x5AU, 0xA5U};

    switch (s_sync_state) {
    case DWIN_SYNC_RESET_SEND:
        if ((int32_t)(now_ms - s_sync_next_ms) < 0) return;
        if (send_frame(reset_frame, sizeof(reset_frame))) {
            s_sync_state = DWIN_SYNC_RESET_WAIT_BOOT;
            s_sync_deadline_ms = now_ms + DWIN_SOFT_RESET_BOOT_WAIT_MS;
            s_sync_step = 0U;
            LOGI("DWIN", "soft reset sent; wait HMI boot\r\n");
        } else if (s_reset_retry_count < DWIN_SOFT_RESET_RETRY_MAX) {
            ++s_reset_retry_count;
            s_sync_next_ms = now_ms + DWIN_SYNC_STEP_INTERVAL_MS;
            LOGW("DWIN", "soft reset retry=%u\r\n",
                 (unsigned)s_reset_retry_count);
        } else {
            s_sync_state = DWIN_SYNC_NORMAL;
            s_boot_sync_complete = true;
            s_next_soft_reset_ms = now_ms + DWIN_SOFT_RESET_INTERVAL_MS;
            LOGE("DWIN", "soft reset failed; resync aborted\r\n");
        }
        break;
    case DWIN_SYNC_RESET_WAIT_BOOT:
        if ((int32_t)(now_ms - s_sync_deadline_ms) < 0) return;
        usart2_flush();
        s_frame_len = 0U;
        s_pending_vp = 0U;
        s_sync_state = DWIN_SYNC_SETTINGS;
        s_sync_step = 0U;
        s_sync_next_ms = now_ms;
        LOGI("DWIN", "sync settings start\r\n");
        break;
    case DWIN_SYNC_SETTINGS:
        sync_settings_step(now_ms);
        break;
    case DWIN_SYNC_DISPLAY:
        sync_display_step(now_ms);
        break;
    case DWIN_SYNC_COLORS:
        sync_colors_step(now_ms);
        break;
    default:
        break;
    }
}

static void handle_frame(const uint8_t *frame, uint8_t length)
{
    const bool header_ok = (frame[0] == 0x5AU && frame[1] == 0xA5U) ||
                           (frame[0] == 0xA5U && frame[1] == 0x5AU);
    if (length < 8U || !header_ok) return;
    const uint8_t payload_len = frame[2];
    if (payload_len + 3U != length || payload_len < 4U) return;
    const uint16_t vp = be16(&frame[4]);
    if (frame[3] == 0x83U) {
        const uint8_t words = frame[6];
        if (words == 0U || (uint16_t)(7U + 2U * words) > length) return;
        if (vp == s_pending_vp && words >= 1U) {
            LOGI("DWIN", "RX read vp=0x%04x value=%u words=%u\r\n",
                 (unsigned)vp, (unsigned)be16(&frame[7]), (unsigned)words);
            s_pending_vp = 0U;
        } else if (s_boot_sync_complete && words >= 1U) {
            LOGI("DWIN", "RX change vp=0x%04x value=%u\r\n",
                 (unsigned)vp, (unsigned)be16(&frame[7]));
            apply_event_setting(vp, be16(&frame[7]));
        }
    } else if (frame[3] == 0x82U) {
        const uint8_t words = (uint8_t)((payload_len - 3U) / 2U);
        if (words == 0U || (uint16_t)(6U + 2U * words) > length) return;
        if (!s_boot_sync_complete) return;
        LOGI("DWIN", "RX change vp=0x%04x value=%u\r\n",
             (unsigned)vp, (unsigned)be16(&frame[6]));
        apply_event_setting(vp, be16(&frame[6]));
    } else {
    }
}

static void receive_process(uint32_t now_ms)
{
    uint8_t byte;
    while (usart2_rx(&byte, 1U) == 1U) {
        if (s_frame_len == 0U && byte != 0x5AU && byte != 0xA5U) continue;
        if (s_frame_len == 0U) s_frame_started_ms = now_ms;
        if (s_frame_len == 1U &&
            !((s_frame[0] == 0x5AU && byte == 0xA5U) ||
              (s_frame[0] == 0xA5U && byte == 0x5AU))) {
            s_frame_len = 0U;
            if (byte == 0x5AU || byte == 0xA5U) {
                s_frame[0] = byte;
                s_frame_len = 1U;
            }
            continue;
        }
        if ((uint32_t)(now_ms - s_frame_started_ms) > DWIN_FRAME_TIMEOUT_MS) s_frame_len = 0U;
        if (s_frame_len < DWIN_FRAME_MAX) s_frame[s_frame_len++] = byte;
        else { s_frame_len = 0U; continue; }
        if (s_frame_len >= 3U && s_frame_len == (uint8_t)(s_frame[2] + 3U)) {
            handle_frame(s_frame, s_frame_len);
            s_frame_len = 0U;
        }
    }
}

static void update_cache(void)
{
    const BLC_Control_t *blc = BLC_Control_GetState();
    DCDC_PowerStatus_t dcdc = {0};
    DCDC_CurrentSample_t current = {0};
    if (blc == NULL) return;
    if (blc->cell_valid_mask == 0xFFU &&
        blc->scan_generation != s_voltage_generation) {
        int32_t values[8];
        for (uint8_t i = 0U; i < 8U; ++i) {
            values[i] = g_bms.cell_voltage_mv[i];
            s_voltage[i] = clamp_word(values[i] / 10);
        }
        s_overview[0] = clamp_word((int32_t)g_bms.cell_voltage_diff_mv / 10);
        s_overview[2] = clamp_word((int32_t)g_bms.cell_voltage_min_mv / 10);
        update_extrema_colors(s_voltage_color_sp, &s_voltage_extrema, values);
        s_voltage_generation = blc->scan_generation;
    }
    {
        const uint32_t generation = BLC_Ntc_GetScanGeneration();
        if (generation != s_temperature_generation) {
            int32_t values[8];
            int16_t max_temperature_x10 = INT16_MIN;
            bool all_valid = true;
            for (uint8_t i = 0U; i < 8U; ++i) {
                const BLC_NtcRecord_t *ntc =
                    BLC_Ntc_GetRecord((uint8_t)(i + 1U));
                if (ntc == NULL || !ntc->valid) {
                    all_valid = false;
                    break;
                }
                values[i] = ntc->temperature_filtered_x10;
            }
            if (all_valid) {
                for (uint8_t i = 0U; i < 8U; ++i) {
                    s_temperature[i] = clamp_word(values[i]);
                    if (values[i] > max_temperature_x10) {
                        max_temperature_x10 = (int16_t)values[i];
                    }
                }
                s_overview[3] = clamp_word(max_temperature_x10);
                update_extrema_colors(s_temperature_color_sp,
                                      &s_temperature_extrema, values);
                s_temperature_generation = generation;
            }
        }
    }
    {
        const uint32_t generation = BLC_Ir_GetScanGeneration();
        if (generation != s_ir_generation) {
            int32_t values[8];
            bool all_valid = true;
            for (uint8_t i = 0U; i < 8U; ++i) {
                const BLC_IrRecord_t *ir =
                    BLC_Ir_GetRecord((uint8_t)(i + 1U));
                if (ir == NULL || !ir->valid) {
                    all_valid = false;
                    break;
                }
                values[i] = ir->resistance_filter_valid
                    ? ir->resistance_filtered_mohm : ir->resistance_mohm;
            }
            if (all_valid) {
                for (uint8_t i = 0U; i < 8U; ++i) {
                    s_ir[i] = clamp_word(values[i]);
                }
                update_extrema_colors(s_ir_color_sp, &s_ir_extrema, values);
                s_ir_generation = generation;
            }
        }
    }
    /* Keep the last balancing current throughout the complete balance
     * sequence.  The state briefly passes through POWER_STOP/RELAX and the
     * IR pulse states while DCDC is intentionally idle; checking only
     * BALANCE_RELAX made the overview value drop to zero during those
     * transitions. */
    const bool balance_sequence =
        blc->state >= BLC_CONTROL_BALANCE_ROUTE_START &&
        blc->state <= BLC_CONTROL_BALANCE_RECOVERY;
    if (blc->state == BLC_CONTROL_BALANCE_RUN) {
        /* During the active pulse, replace the cached value with the latest
         * valid DCDC feedback sample. */
        if (DCDC_PowerGetStatus(&dcdc) &&
            dcdc.state != DCDC_STATE_IDLE &&
            dcdc_current_get_sample(&current) && current.valid) {
            s_overview[1] = clamp_word(current.current_ma / 10);
        }
    } else if (balance_sequence) {
        /* DCDC is intentionally idle during relax/IR/stop transitions.
         * Keep the last valid balancing current visible until the sequence
         * leaves the balance state machine. */
    } else {
        /* IR, startup scan, normal scan and idle are not balancing output. */
        s_overview[1] = 0U;
    }
}

void DWIN_Init(void)
{
    memset(s_voltage, 0, sizeof(s_voltage));
    s_voltage_generation = 0U;
    memset(s_temperature, 0, sizeof(s_temperature));
    s_temperature_generation = 0U;
    memset(s_ir, 0, sizeof(s_ir));
    s_ir_generation = 0U;
    memset(s_overview, 0, sizeof(s_overview));
    s_voltage_extrema = (DWIN_ExtremaState_t){0U, 0U, false};
    s_temperature_extrema = (DWIN_ExtremaState_t){0U, 0U, false};
    s_ir_extrema = (DWIN_ExtremaState_t){0U, 0U, false};
    DWIN_ConfigDefaults(&s_config);
    if (!DWIN_ConfigLoad(&s_config)) {
        DWIN_ConfigDefaults(&s_config);
        (void)DWIN_ConfigSave(&s_config);
    }
    s_pending_config = s_config;
    s_runtime_config_pending = true;
    s_config_save_pending = false;
    s_config_stable_deadline_ms = 0U;
    s_config_deferred_logged = false;
    s_boot_sync_complete = false;
    s_sync_state = DWIN_SYNC_SETTINGS;
    s_sync_step = 0U;
    s_sync_next_ms = HAL_GetTick() + DWIN_SYNC_STEP_INTERVAL_MS;
    s_sync_deadline_ms = 0U;
    s_reset_retry_count = 0U;
    s_next_soft_reset_ms = 0U;
    s_pending_vp = 0U;
    s_next_refresh_ms = HAL_GetTick();
    LOGI("DWIN", "config loaded from flash delta=%u current=%u temp=%u\r\n",
         (unsigned)s_config.delta_voltage_cV,
         (unsigned)s_config.balance_current_cA,
         (unsigned)s_config.overtemperature_c);
}

void DWIN_Process(uint32_t now_ms)
{
    if (s_sync_state != DWIN_SYNC_NORMAL) {
        usart2_flush();
        s_frame_len = 0U;
        sync_process(now_ms);
        return;
    }

    receive_process(now_ms);
    process_pending_config_save(now_ms);
    if (BLC_Control_GetState() != NULL && !try_apply_config()) {
        /* Keep the pending configuration until the next safe point. */
    }
    if (s_pending_vp != 0U &&
        (uint32_t)(now_ms - s_pending_ms) > 100U) {
        s_pending_vp = 0U;
    }
    update_cache();
    if ((int32_t)(now_ms - s_next_soft_reset_ms) >= 0) {
        (void)DWIN_RequestSoftReset();
        return;
    }
    if ((int32_t)(now_ms - s_next_refresh_ms) >= 0) {
        DWIN_WriteWords(0x1000U, s_overview, 4U);
        DWIN_WriteWords(0x1004U, s_voltage, 8U);
        DWIN_WriteWords(0x1012U, s_temperature, 8U);
        DWIN_WriteWords(0x1021U, s_ir, 8U);
        s_next_refresh_ms = now_ms + DWIN_DISPLAY_REFRESH_MS;
    }
}
