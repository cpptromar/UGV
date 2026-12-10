#include "sensor_filter.h"
#include "phoenix_config.h"
#include <math.h>
#include <string.h>

_Static_assert(CH_COUNT <= 32, "Channel mask must fit in uint32_t");

static float median3(float a, float b, float c)
{
    if (a > b) { float tmp = a; a = b; b = tmp; }
    if (b > c) { float tmp = b; b = c; c = tmp; }
    return a > b ? a : b;
}

void sensor_filter_init(SensorFilter *filter)
{
    memset(filter, 0, sizeof(*filter));
}

static bool valid_number(PhoenixChannel channel, float value)
{
    if (!isfinite(value)) { return false; }
    switch (channel)
    {
        case CH_SHT_TEMP_C: case CH_SCD_TEMP_C:
            return value >= -273.15f; /* physical check, not sensor rating */
        case CH_SHT_RH_PCT: case CH_SCD_RH_PCT:
            return value >= 0.0f && value <= 100.0f;
        case CH_VOC_RAW: case CH_NOX_RAW:
            return value >= 0.0f && value <= 65535.0f;
        default:
            return value >= 0.0f;
    }
}

static bool filter_one(ChannelFilter *f, const SensorSample *raw,
                       PhoenixChannel ch, uint32_t now_ms)
{
    const ChannelConfig *cfg = &phoenix_channel_config[ch];
    SensorSample sample = *raw;
    if (sample_usable(sample.quality) && !valid_number(ch, sample.value))
    {
        sample.quality = SAMPLE_FAULT;
    }
    if (sample_usable(sample.quality) &&
        elapsed_ms(now_ms, sample.sample_ms) > cfg->stale_ms)
    {
        sample.quality = SAMPLE_STALE;
    }

    if (f->seen && sample.epoch != f->last.epoch)
    {
        memset(f, 0, sizeof(*f));
    }
    const bool duplicate = f->seen && sample.sample_ms == f->last.sample_ms;
    const bool old = f->seen && !duplicate &&
                     elapsed_ms(sample.sample_ms, f->last.sample_ms) >= UINT32_C(0x80000000);
    if (!sample_usable(sample.quality) || old)
    {
        /* Keep the last accepted identity so an old cached sample cannot
         * become fresh just because a fault occurred between updates. */
        f->initialized = false;
        f->count = 0U;
        f->next = 0U;
        f->filtered = sample;
        if (old) { f->filtered.quality = SAMPLE_STALE; }
        return false;
    }
    if (duplicate)
    {
        if (!f->initialized) { f->filtered.quality = SAMPLE_STALE; }
        else if (sample.quality == SAMPLE_DEGRADED)
        { f->filtered.quality = SAMPLE_DEGRADED; }
        return false;
    }

    const uint32_t dt_ms = elapsed_ms(sample.sample_ms, f->last.sample_ms);
    if (dt_ms > cfg->stale_ms)
    {
        f->initialized = false;
        f->count = 0U;
        f->next = 0U;
    }
    f->recent[f->next] = sample.value;
    f->next = (uint8_t)((f->next + 1U) % 3U);
    if (f->count < 3U) { ++f->count; }
    const float median = f->count == 3U ?
        median3(f->recent[0], f->recent[1], f->recent[2]) : sample.value;
    float value = median;
    if (f->initialized)
    {
        const float dt_s = (float)dt_ms * 0.001f;
        const float alpha = 1.0f - expf(-dt_s / cfg->filter_tau_s);
        value = (1.0f - alpha) * f->filtered.value + alpha * median;
    }
    f->last = sample;
    f->seen = true;
    f->initialized = isfinite(value);
    f->filtered = sample;
    f->filtered.value = value;
    if (!f->initialized) { f->filtered.quality = SAMPLE_FAULT; }
    return f->initialized;
}

uint32_t sensor_filter_update(SensorFilter *filter, const SensorSnapshot *raw,
                              uint32_t now_ms, SensorSnapshot *out)
{
    uint32_t fresh = 0U;
    for (unsigned i = 0U; i < CH_COUNT; ++i)
    {
        if (filter_one(&filter->channel[i], &raw->channel[i],
                       (PhoenixChannel)i, now_ms))
        {
            fresh |= UINT32_C(1) << i;
        }
        out->channel[i] = filter->channel[i].filtered;
    }
    return fresh;
}
