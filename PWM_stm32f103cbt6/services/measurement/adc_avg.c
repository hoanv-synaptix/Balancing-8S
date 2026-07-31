/*
 * adc_avg.c — Software circular averaging for cell voltages.
 *
 * Per Excel spec:
 *   V_CELL rate = 10ms
 *   V_RC  rate = 10ms
 *
 * Architecture:
 *   - adc_scan_8cells() is called every 10ms (g_tick_10ms).
 *     It reads all 8 cells once and stores into the circular buffer.
 *   - bms_loop() (100ms tick) reads the buffer, averages, and converts.
 *
 * Buffer layout: [cell0_V][cell1_V]...[cell7_V][cell0_VR]...[cell7_VR]
 *                [cell0_NTC]...[cell7_NTC]
 *
 * Samples per cell: 10 samples @ 10ms = 100ms measurement window.
 */

#include "adc_avg.h"
#include "bms_data.h"
#include "stm32f1xx.h"

#define NUM_CELLS    8
#define AVG_WINDOW   10   /* 10 samples × 10ms = 100ms window */

/* Circular buffer: oldest write index */
static uint8_t s_head = 0;

/* Buffers — organized by sample index first (circular), then by cell */
static uint16_t s_v_buf[AVG_WINDOW][NUM_CELLS];
static uint16_t s_vr_buf[AVG_WINDOW][NUM_CELLS];
static uint16_t s_ntc_buf[AVG_WINDOW][NUM_CELLS];

/* ISR-safety: disable interrupts while writing sample slot */
static void disable_irq(void) { __disable_irq(); }
static void enable_irq(void)  { __enable_irq(); }

/* Called every 10ms (g_tick_10ms) from bms_loop context.
 * Stores one raw sample per cell into the circular buffer. */
void adc_avg_push_sample(
        const uint16_t cell_v[NUM_CELLS],
        const uint16_t cell_vr[NUM_CELLS],
        const uint16_t cell_ntc[NUM_CELLS]) {

    uint8_t h = s_head;  /* local copy for interrupt safety */

    disable_irq();
    for (int i = 0; i < NUM_CELLS; i++) {
        s_v_buf[h][i]   = cell_v[i];
        s_vr_buf[h][i]  = cell_vr[i];
        s_ntc_buf[h][i] = cell_ntc[i];
    }
    s_head = (h + 1) % AVG_WINDOW;
    enable_irq();
}

/* Compute and store 10-sample averages into g_bms.
 * Called from bms_loop() at 100ms tick. */
void adc_avg_compute(void) {
    for (int i = 0; i < NUM_CELLS; i++) {
        uint32_t sum_v = 0, sum_vr = 0, sum_ntc = 0;
        for (int s = 0; s < AVG_WINDOW; s++) {
            sum_v   += s_v_buf[s][i];
            sum_vr  += s_vr_buf[s][i];
            sum_ntc += s_ntc_buf[s][i];
        }
        g_bms.adc_cell_voltage[i]    = (uint16_t)(sum_v   / AVG_WINDOW);
        g_bms.adc_cell_vr[i]           = (uint16_t)(sum_vr  / AVG_WINDOW);
        g_bms.adc_external_ntc[i]     = (uint16_t)(sum_ntc / AVG_WINDOW);
    }
}
