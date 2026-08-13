#include "blc_ntc.h"
#include "bms_data.h"
#include "logger.h"
#include "stm32f1xx_hal.h"

#include <stdio.h>
#include <stdlib.h>

static void fail(const char *message, unsigned line)
{
    fprintf(stderr, "FAIL line %u: %s\n", line, message);
    exit(EXIT_FAILURE);
}

#define CHECK(c, m) do { if (!(c)) fail((m), __LINE__); } while (0)

static GPIO_TypeDef s_gpio_a;
static GPIO_TypeDef s_gpio_b;
static GPIO_TypeDef s_gpio_c;
GPIO_TypeDef *GPIOA = &s_gpio_a;
GPIO_TypeDef *GPIOB = &s_gpio_b;
GPIO_TypeDef *GPIOC = &s_gpio_c;
volatile bms_data_t g_bms;
static uint16_t s_pin_history[16];
static GPIO_PinState s_state_history[16];
static uint8_t s_history_count;

void HAL_GPIO_WritePin(GPIO_TypeDef *port, uint16_t pin, GPIO_PinState state)
{ (void)port; if (s_history_count < 16U) { s_pin_history[s_history_count] = pin; s_state_history[s_history_count++] = state; } }
uint32_t HAL_GetTick(void) { return 0U; }
uint32_t adc_get_vdd_uv(void) { return 3300000U; }
bool ADC_InjectedReadChannel(uint32_t channel, uint16_t *raw_value)
{ (void)channel; (void)raw_value; return false; }
bool logger_log(logger_level_t level, const char *tag, const char *format, ...)
{ (void)level; (void)tag; (void)format; return true; }

int main(void)
{
    const uint16_t room[BLC_NTC_SAMPLE_COUNT] =
        {255U, 256U, 256U, 257U, 256U, 256U, 256U, 256U};
    const uint16_t high_rail[BLC_NTC_SAMPLE_COUNT] =
        {4094U, 4094U, 4094U, 4094U, 4094U, 4094U, 4094U, 4094U};
    const BLC_NtcRecord_t *record;

    BLC_Ntc_Init();
    BLC_Ntc_Evaluate(1U, room, 100U, BLC_NTC_FLAG_NONE);
    record = BLC_Ntc_GetRecord(1U);
    CHECK(record != NULL && record->valid, "default profile yields valid sample");
    CHECK(record->raw == 256U, "median raw");
    CHECK(record->resistance_ohm >= 9900U && record->resistance_ohm <= 10100U,
          "150k divider calculates 10k NTC");
    CHECK(record->temperature_x10 >= 245 && record->temperature_x10 <= 255,
          "10k B4050 is near 25C");
    CHECK((record->flags & BLC_NTC_FLAG_PROFILE_PROVISIONAL) != 0U,
          "default profile marked provisional");
    CHECK(!BLC_Ntc_SetConfig(999U, 4050U), "reject invalid R25");
    CHECK(!BLC_Ntc_SetConfig(10000U, 7000U), "reject invalid beta");
    CHECK(BLC_Ntc_SetConfig(10000U, 3950U), "accept profile");
    BLC_Ntc_Evaluate(1U, high_rail, 101U, BLC_NTC_FLAG_NONE);
    record = BLC_Ntc_GetRecord(1U);
    CHECK(!record->valid, "high rail invalidates current record");
    CHECK((record->flags & BLC_NTC_FLAG_RAW_HIGH_OPEN) != 0U,
          "high rail is open/cold guard");

    s_history_count = 0U;
    BLC_Ntc_Init();
    s_history_count = 0U;
    BLC_Ntc_Process(0U, true);
    CHECK(s_history_count == 5U, "mux selection has five GPIO writes");
    CHECK(s_pin_history[0] == GPIO_PIN_9 && s_state_history[0] == GPIO_PIN_SET,
          "disable mux before address change");
    CHECK(s_pin_history[1] == GPIO_PIN_13 && s_pin_history[2] == GPIO_PIN_14 &&
          s_pin_history[3] == GPIO_PIN_15, "program A/B/C address");
    CHECK(s_pin_history[4] == GPIO_PIN_9 && s_state_history[4] == GPIO_PIN_RESET,
          "enable mux after address change");
    puts("BLC NTC host tests: PASS");
    return EXIT_SUCCESS;
}
