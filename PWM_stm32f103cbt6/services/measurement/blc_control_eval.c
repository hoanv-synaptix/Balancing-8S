#include "blc_control.h"
#include <stddef.h>

bool BLC_Control_EvaluateRaw(const uint16_t cell_raw[BLC_CONTROL_CELL_COUNT],
                             uint16_t *min_raw,
                             uint16_t *max_raw,
                             uint16_t *delta_raw,
                             uint8_t *min_index,
                             uint8_t *max_index)
{
    uint16_t min_value;
    uint16_t max_value;
    uint8_t min_pos;
    uint8_t max_pos;

    if ((cell_raw == NULL) || (min_raw == NULL) || (max_raw == NULL) ||
        (delta_raw == NULL) || (min_index == NULL) || (max_index == NULL)) {
        return false;
    }

    min_value = cell_raw[0];
    max_value = cell_raw[0];
    min_pos = 0u;
    max_pos = 0u;
    for (uint8_t i = 1u; i < BLC_CONTROL_CELL_COUNT; i++) {
        if (cell_raw[i] < min_value) {
            min_value = cell_raw[i];
            min_pos = i;
        }
        if (cell_raw[i] > max_value) {
            max_value = cell_raw[i];
            max_pos = i;
        }
    }

    *min_raw = min_value;
    *max_raw = max_value;
    *delta_raw = (uint16_t)(max_value - min_value);
    *min_index = min_pos;
    *max_index = max_pos;
    return true;
}
