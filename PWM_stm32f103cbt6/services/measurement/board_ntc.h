#ifndef BOARD_NTC_H
#define BOARD_NTC_H

#include <stdbool.h>
#include <stdint.h>

#define BOARD_NTC_SAMPLE_INTERVAL_MS 1000UL
#define BOARD_NTC_STARTUP_DELAY_MS   3000UL
#define BOARD_NTC_SAMPLE_COUNT        8U
#define BOARD_NTC_R25_OHM             10000UL
#define BOARD_NTC_BETA                3453UL
#define BOARD_NTC_PULLUP_OHM          150000UL
#define BOARD_NTC_DEFAULT_MAX_TEMP_X10 1000
#define BOARD_NTC_MIN_MAX_TEMP_X10    0
#define BOARD_NTC_MAX_MAX_TEMP_X10    1500
#define BOARD_NTC_RAW_LOW_RAIL        1U
#define BOARD_NTC_RAW_HIGH_RAIL       4094U

typedef enum {
    BOARD_NTC_FLAG_NONE = 0U,
    BOARD_NTC_FLAG_ADC_ERROR = (1UL << 0),
    BOARD_NTC_FLAG_RAW_LOW_SHORT = (1UL << 1),
    BOARD_NTC_FLAG_RAW_HIGH_OPEN = (1UL << 2)
} board_ntc_flag_t;

typedef struct {
    bool valid;
    bool protection_tripped;
    uint16_t raw;
    uint32_t resistance_ohm;
    int16_t temperature_x10;
    int16_t max_temperature_x10;
    uint32_t flags;
    uint32_t timestamp_ms;
} board_ntc_status_t;

void board_ntc_init(void);
void board_ntc_process(uint32_t now_ms);
bool board_ntc_set_max_temperature_x10(uint32_t temperature_x10);
bool board_ntc_get_status(board_ntc_status_t *status);

#endif
