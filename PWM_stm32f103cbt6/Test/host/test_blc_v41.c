#include <assert.h>
#include <stdint.h>
#include <stdio.h>

#include "blc_v41_observer.h"

static BLC_V4_PulseRecord_t make_record(uint32_t pulse_id,
                                        int64_t q_mA_us,
                                        int32_t improvement_mv,
                                        uint32_t flags)
{
    BLC_V4_PulseRecord_t record = {0};

    record.pulse_id = pulse_id;
    record.charge.q_mA_us = q_mA_us;
    record.charge.sample_count = 10U;
    record.improvement_mv = improvement_mv;
    record.response_valid = (flags == BLC_V4_FLAG_NONE && q_mA_us > 0);
    record.learning_flags = flags;
    return record;
}

static void test_seed_and_ema(void)
{
    BLC_V4_PulseRecord_t first = make_record(1U, 1000000LL, 100, 0U);
    BLC_V4_PulseRecord_t second = make_record(2U, 2000000LL, 200, 0U);
    const BLC_V41_Observer_t *status;

    BLC_V41_Reset();
    BLC_V41_ProcessRecord(&first);
    status = BLC_V41_GetStatus();
    assert(status->initialized);
    assert(status->valid_count == 1U);
    assert(status->q_ema_mA_us == 1000000LL);
    assert(status->improvement_ema_mv == 100);
    assert(status->response_ema_x1e9 == 100000);
    assert(status->response_min_x1e9 == 100000);
    assert(status->response_max_x1e9 == 100000);

    BLC_V41_ProcessRecord(&second);
    status = BLC_V41_GetStatus();
    assert(status->valid_count == 2U);
    assert(status->q_ema_mA_us == 1125000LL);
    assert(status->improvement_ema_mv == 112);
    assert(status->response_ema_x1e9 == 100000);
    assert(status->last_pulse_id == 2U);
    assert(status->quality_valid);

    BLC_V41_ProcessRecord(&second);
    assert(BLC_V41_GetStatus()->valid_count == 2U);
}

static void test_rejected_records(void)
{
    BLC_V4_PulseRecord_t invalid_q = make_record(3U, 0LL, 100, 0U);
    BLC_V4_PulseRecord_t invalid_flag = make_record(
        4U, 1000000LL, 100, BLC_V4_FLAG_DECAY_TIMEOUT);
    const BLC_V41_Observer_t *status;

    BLC_V41_Reset();
    BLC_V41_ProcessRecord(&invalid_q);
    status = BLC_V41_GetStatus();
    assert(status->rejected_count == 1U);
    assert(!status->initialized);
    assert(!status->quality_valid);

    BLC_V41_ProcessRecord(&invalid_flag);
    status = BLC_V41_GetStatus();
    assert(status->rejected_count == 2U);
    assert(status->last_learning_flags == BLC_V4_FLAG_DECAY_TIMEOUT);
}

static void test_reset(void)
{
    BLC_V4_PulseRecord_t record = make_record(5U, 1000000LL, 100, 0U);

    BLC_V41_ProcessRecord(&record);
    BLC_V41_Reset();
    assert(!BLC_V41_GetStatus()->initialized);
    assert(BLC_V41_GetStatus()->valid_count == 0U);
    assert(BLC_V41_GetStatus()->rejected_count == 0U);
    assert(BLC_V41_GetStatus()->q_ema_mA_us == 0LL);
}

int main(void)
{
    test_seed_and_ema();
    test_rejected_records();
    test_reset();
    puts("BLC V4.1 host tests: PASS");
    return 0;
}
