#include "dwin.h"

#include "bms_data.h"
#include "blc_control.h"
#include "blc_ir.h"
#include "blc_ntc.h"
#include "board_ntc.h"
#include "dcdc_current.h"
#include "dcdc_power.h"
#include "dwin_config.h"
#include "logger.h"
#include "usart.h"

#include <limits.h>
#include <string.h>

#define DWIN_BOOT_READ_INTERVAL_MS 100UL
#define DWIN_TX_MIN_INTERVAL_MS    1000UL
#define DWIN_FRAME_MAX        64U
#define DWIN_FRAME_TIMEOUT_MS 30UL

static uint16_t s_voltage[8];
static uint16_t s_temperature[8];
static uint16_t s_ir[8];
static uint16_t s_overview[4];
static DWIN_BlcConfig_t s_config;
static bool s_config_applied;
static uint16_t s_pending_vp;
static uint32_t s_pending_ms;
static uint8_t s_setting_index;
static uint8_t s_boot_reads_done;
static uint16_t s_setting_candidate[3];
static uint8_t s_setting_same[3];
static uint32_t s_next_poll_ms;
static uint32_t s_next_tx_ms;
static bool s_tx_initialized;
static uint16_t s_last_voltage[8];
static uint16_t s_last_temperature[8];
static uint16_t s_last_ir[8];
static uint16_t s_last_overview[4];
static uint8_t s_frame[DWIN_FRAME_MAX];
static uint8_t s_frame_len;
static uint32_t s_frame_started_ms;
static const uint16_t s_setting_vps[3] = {0x1029U, 0x1030U, 0x1031U};

static uint16_t be16(const uint8_t *p) { return (uint16_t)(((uint16_t)p[0] << 8) | p[1]); }
static uint16_t clamp_word(int32_t value)
{
    if (value <= 0) return 0U;
    return value > 65535 ? 65535U : (uint16_t)value;
}

static uint16_t signed_word(int32_t value)
{
    if (value < -32768) value = -32768;
    if (value > 32767) value = 32767;
    return (uint16_t)(int16_t)value;
}

static void send_frame(const uint8_t *data, uint8_t length)
{
    const uint16_t sent = usart2_tx(data, length);
    if (sent != length) {
        LOGW("DWIN", "TX failed len=%u sent=%u\r\n",
             (unsigned)length, (unsigned)sent);
    }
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
    send_frame(frame, (uint8_t)(6U + 2U * count));
}

void DWIN_RequestRead(uint16_t vp)
{
    const uint8_t frame[] = {0xA5U, 0x5AU, 0x04U, 0x83U,
                             (uint8_t)(vp >> 8), (uint8_t)vp, 0x01U};
    send_frame(frame, sizeof(frame));
    s_pending_vp = vp;
    s_pending_ms = HAL_GetTick();
}

static uint16_t setting_vp(void)
{
    return s_setting_vps[s_setting_index];
}

static void apply_config(void)
{
    DCDC_RuntimeConfig_t dcdc;
    const BLC_Control_t *blc = BLC_Control_GetState();
    if (blc == NULL || blc->balance_active) return;
    if (!BLC_Control_SetDeltaThresholdMv((uint32_t)s_config.delta_voltage_cV * 10U)) {
        LOGW("DWIN", "delta apply deferred value=%u\r\n", (unsigned)s_config.delta_voltage_cV);
    }
    if (!board_ntc_set_max_temperature_x10((uint32_t)s_config.overtemperature_c * 10U)) {
        LOGW("DWIN", "temperature apply rejected value=%u\r\n", (unsigned)s_config.overtemperature_c);
    }
    if (DCDC_PowerGetConfig(&dcdc)) {
        dcdc.current_max_ma = (int32_t)s_config.balance_current_cA * 10;
        dcdc.current_setpoint_ma = dcdc.current_max_ma;
        if (!DCDC_PowerSetConfig(&dcdc)) {
            LOGW("DWIN", "current apply deferred value=%umA\r\n",
                 (unsigned)dcdc.current_max_ma);
        }
    }
}

static void accept_setting(uint16_t vp, uint16_t value)
{
    uint8_t index = 0U;
    while (index < 3U && s_setting_vps[index] != vp) ++index;
    if (index >= 3U) return;
    if (value == s_setting_candidate[index]) {
        if (s_setting_same[index] < 3U) ++s_setting_same[index];
    } else {
        s_setting_candidate[index] = value;
        s_setting_same[index] = 1U;
    }
    if (s_setting_same[index] < 3U) return;
    DWIN_BlcConfig_t next = s_config;
    if (vp == 0x1029U) next.delta_voltage_cV = value;
    else if (vp == 0x1030U) next.balance_current_cA = value;
    else next.overtemperature_c = value;
    const bool range_ok =
        next.delta_voltage_cV >= DWIN_CONFIG_DELTA_MIN_CV &&
        next.delta_voltage_cV <= DWIN_CONFIG_DELTA_MAX_CV &&
        next.balance_current_cA >= DWIN_CONFIG_CURRENT_MIN_CA &&
        next.balance_current_cA <= DWIN_CONFIG_CURRENT_MAX_CA &&
        next.overtemperature_c >= DWIN_CONFIG_TEMP_MIN_C &&
        next.overtemperature_c <= DWIN_CONFIG_TEMP_MAX_C;
    if (!range_ok) {
        LOGW("DWIN", "setting invalid vp=0x%04x value=%u\r\n", vp, value);
        return;
    }
    if (next.delta_voltage_cV != s_config.delta_voltage_cV ||
        next.balance_current_cA != s_config.balance_current_cA ||
        next.overtemperature_c != s_config.overtemperature_c) {
        s_config = next;
        if (DWIN_ConfigSave(&s_config)) {
            apply_config();
        } else {
            LOGW("DWIN", "setting save failed vp=0x%04x\r\n", vp);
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

    if (next.delta_voltage_cV < DWIN_CONFIG_DELTA_MIN_CV ||
        next.delta_voltage_cV > DWIN_CONFIG_DELTA_MAX_CV ||
        next.balance_current_cA < DWIN_CONFIG_CURRENT_MIN_CA ||
        next.balance_current_cA > DWIN_CONFIG_CURRENT_MAX_CA ||
        next.overtemperature_c < DWIN_CONFIG_TEMP_MIN_C ||
        next.overtemperature_c > DWIN_CONFIG_TEMP_MAX_C) {
        LOGW("DWIN", "setting invalid vp=0x%04x value=%u\r\n",
             (unsigned)vp, (unsigned)value);
        return;
    }
    if (next.delta_voltage_cV == s_config.delta_voltage_cV &&
        next.balance_current_cA == s_config.balance_current_cA &&
        next.overtemperature_c == s_config.overtemperature_c) return;

    s_config = next;
    if (DWIN_ConfigSave(&s_config)) {
        apply_config();
    } else {
        LOGW("DWIN", "setting save failed vp=0x%04x\r\n", (unsigned)vp);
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
            accept_setting(vp, be16(&frame[7]));
        s_pending_vp = 0U;
        s_setting_index = (uint8_t)((s_setting_index + 1U) % 3U);
            if (s_boot_reads_done < 3U) ++s_boot_reads_done;
        } else if (s_pending_vp == 0U && words >= 1U) {
            LOGI("DWIN", "RX change vp=0x%04x value=%u\r\n",
                 (unsigned)vp, (unsigned)be16(&frame[7]));
            apply_event_setting(vp, be16(&frame[7]));
        }
    } else if (frame[3] == 0x82U) {
        const uint8_t words = (uint8_t)((payload_len - 3U) / 2U);
        if (words == 0U || (uint16_t)(6U + 2U * words) > length) return;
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
    int16_t max_temperature_x10 = INT16_MIN;
    bool temperature_valid = false;
    if (blc == NULL) return;
    for (uint8_t i = 0U; i < 8U; ++i) {
        if ((blc->cell_valid_mask & (uint8_t)(1U << i)) != 0U) {
            s_voltage[i] = clamp_word((int32_t)g_bms.cell_voltage_mv[i] / 10);
        }
        const BLC_NtcRecord_t *ntc = BLC_Ntc_GetRecord((uint8_t)(i + 1U));
        if (ntc != NULL && ntc->valid) {
            /* DWIN temperature VP is signed x10 degrees Celsius. */
            s_temperature[i] = signed_word(ntc->temperature_x10);
            if (!temperature_valid || ntc->temperature_x10 > max_temperature_x10) {
                max_temperature_x10 = ntc->temperature_x10;
            }
            temperature_valid = true;
        }
        const BLC_IrRecord_t *ir = BLC_Ir_GetRecord((uint8_t)(i + 1U));
        if (ir != NULL && ir->valid) s_ir[i] = clamp_word((int32_t)ir->resistance_mohm * 10);
    }
    if (blc->cell_valid_mask == 0xFFU) {
        s_overview[0] = clamp_word((int32_t)g_bms.cell_voltage_diff_mv / 10);
        s_overview[2] = clamp_word((int32_t)g_bms.cell_voltage_max_mv / 10);
    }
    if (temperature_valid) s_overview[3] = signed_word(max_temperature_x10);
    if (blc->balance_active && DCDC_PowerGetStatus(&dcdc) &&
        dcdc.state != DCDC_STATE_IDLE && dcdc_current_get_sample(&current) && current.valid) {
        s_overview[1] = clamp_word(current.current_ma / 10);
    } else {
        s_overview[1] = 0U;
    }
}

static void transmit_changed_data(uint32_t now_ms)
{
    if (s_tx_initialized && (int32_t)(now_ms - s_next_tx_ms) < 0) return;

    if (!s_tx_initialized || memcmp(s_overview, s_last_overview,
                                    sizeof(s_overview)) != 0) {
        DWIN_WriteWords(0x1000U, s_overview, 4U);
        memcpy(s_last_overview, s_overview, sizeof(s_overview));
    }
    if (!s_tx_initialized || memcmp(s_voltage, s_last_voltage,
                                    sizeof(s_voltage)) != 0) {
        DWIN_WriteWords(0x1004U, s_voltage, 8U);
        memcpy(s_last_voltage, s_voltage, sizeof(s_voltage));
    }
    if (!s_tx_initialized || memcmp(s_temperature, s_last_temperature,
                                    sizeof(s_temperature)) != 0) {
        DWIN_WriteWords(0x1012U, s_temperature, 8U);
        memcpy(s_last_temperature, s_temperature, sizeof(s_temperature));
    }
    if (!s_tx_initialized || memcmp(s_ir, s_last_ir, sizeof(s_ir)) != 0) {
        DWIN_WriteWords(0x1021U, s_ir, 8U);
        memcpy(s_last_ir, s_ir, sizeof(s_ir));
    }
    s_tx_initialized = true;
    s_next_tx_ms = now_ms + DWIN_TX_MIN_INTERVAL_MS;
}

void DWIN_Init(void)
{
    memset(s_voltage, 0, sizeof(s_voltage));
    memset(s_temperature, 0, sizeof(s_temperature));
    memset(s_ir, 0, sizeof(s_ir));
    memset(s_overview, 0, sizeof(s_overview));
    DWIN_ConfigDefaults(&s_config);
    if (!DWIN_ConfigLoad(&s_config)) {
        DWIN_ConfigDefaults(&s_config);
        (void)DWIN_ConfigSave(&s_config);
    }
    s_config_applied = false;
    s_pending_vp = 0U;
    s_setting_index = 0U;
    s_boot_reads_done = 0U;
    memset(s_setting_candidate, 0, sizeof(s_setting_candidate));
    memset(s_setting_same, 0, sizeof(s_setting_same));
    memset(s_last_voltage, 0, sizeof(s_last_voltage));
    memset(s_last_temperature, 0, sizeof(s_last_temperature));
    memset(s_last_ir, 0, sizeof(s_last_ir));
    memset(s_last_overview, 0, sizeof(s_last_overview));
    s_tx_initialized = false;
    s_next_tx_ms = HAL_GetTick();
    s_next_poll_ms = HAL_GetTick() + DWIN_BOOT_READ_INTERVAL_MS;
}

void DWIN_Process(uint32_t now_ms)
{
    receive_process(now_ms);
    if (!s_config_applied && BLC_Control_GetState() != NULL &&
        !BLC_Control_GetState()->balance_active) {
        apply_config();
        s_config_applied = true;
    }
    if (s_pending_vp != 0U && (uint32_t)(now_ms - s_pending_ms) > 100U) s_pending_vp = 0U;
    update_cache();
    transmit_changed_data(now_ms);
    if (s_boot_reads_done < 3U && s_pending_vp == 0U &&
        (int32_t)(now_ms - s_next_poll_ms) >= 0) {
        DWIN_RequestRead(setting_vp());
        s_next_poll_ms = now_ms + DWIN_BOOT_READ_INTERVAL_MS;
    }
}
