#include "sensor_history.h"
#include <math.h>
#include <string.h>

void sensor_history_init(SensorHistory *history)
{
    memset(history, 0, sizeof(*history));
}

bool sensor_history_push(SensorHistory *history, const SensorSnapshot *snapshot,
                         uint32_t fresh_mask, uint32_t now_ms)
{
    if (history->count != 0U)
    {
        const size_t last = (history->next + HISTORY_CAPACITY - 1U) % HISTORY_CAPACITY;
        const uint32_t dt = elapsed_ms(now_ms, history->frame[last].frame_ms);
        if (dt < HISTORY_PERIOD_MS || dt >= UINT32_C(0x80000000)) { return false; }
    }
    HistoryFrame *frame = &history->frame[history->next];
    frame->frame_ms = now_ms;
    frame->snapshot = *snapshot;
    frame->fresh_mask = fresh_mask;
    history->next = (history->next + 1U) % HISTORY_CAPACITY;
    if (history->count < HISTORY_CAPACITY) { ++history->count; }
    return true;
}

WindowStats sensor_history_stats(const SensorHistory *history, PhoenixChannel ch,
                                 uint32_t now_ms, uint32_t window_ms)
{
    WindowStats stats = {0};
    if ((unsigned)ch >= CH_COUNT || window_ms == 0U || window_ms > 120000U)
    { return stats; }
    if (history->count == 0U) { return stats; }
    const size_t latest = (history->next + HISTORY_CAPACITY - 1U) % HISTORY_CAPACITY;
    const SensorSample *current = &history->frame[latest].snapshot.channel[ch];
    if (!sample_usable(current->quality) ||
        elapsed_ms(now_ms, current->sample_ms) > phoenix_channel_config[ch].stale_ms)
    { return stats; }
    float mean_t = 0.0f, covariance = 0.0f, variance_t = 0.0f;
    uint32_t newest_age = 0U, oldest_age = 0U, epoch = 0U;
    bool epoch_set = false;
    for (size_t i = 0U; i < history->count; ++i)
    {
        const size_t index = (history->next + HISTORY_CAPACITY - 1U - i) % HISTORY_CAPACITY;
        const HistoryFrame *frame = &history->frame[index];
        const SensorSample *sample = &frame->snapshot.channel[ch];
        if (elapsed_ms(now_ms, frame->frame_ms) > window_ms) { break; }
        /* Do not bridge a fault or a sensor restart with a trend. */
        if (!sample_usable(sample->quality) || !isfinite(sample->value)) { break; }
        if (!epoch_set) { epoch = sample->epoch; epoch_set = true; }
        if (sample->epoch != epoch) { break; }
        if ((frame->fresh_mask & (UINT32_C(1) << (unsigned)ch)) == 0U) { continue; }
        const uint32_t age = elapsed_ms(now_ms, sample->sample_ms);
        if (age > window_ms) { continue; }
        if (stats.samples == 0U) { newest_age = age; }
        else if (age <= oldest_age) { continue; }
        oldest_age = age;
        /* Centered online regression avoids large absolute tick values. */
        const float t = -(float)age * 0.001f;
        ++stats.samples;
        const float n = (float)stats.samples;
        const float dt = t - mean_t;
        mean_t += dt / n;
        const float dy = sample->value - stats.mean;
        stats.mean += dy / n;
        covariance += dt * (sample->value - stats.mean);
        variance_t += dt * (t - mean_t);
    }
    if (stats.samples == 0U) { return stats; }
    stats.span_ms = oldest_age - newest_age;
    stats.full_window = stats.span_ms == window_ms;
    if (stats.samples >= 2U && variance_t > 0.0f)
    {
        stats.slope_per_s = covariance / variance_t;
        stats.slope_valid = isfinite(stats.slope_per_s) && isfinite(stats.mean);
    }
    return stats;
}
