#include "baseline_manager.h"
#include "baseline_config.h"
#include "phoenix_config.h"
#include <math.h>
#include <string.h>

static uint32_t bit(unsigned i) { return UINT32_C(1) << i; }
static bool enough(uint32_t mask)
{
    return (mask & BASELINE_REQUIRED_MASK) == BASELINE_REQUIRED_MASK &&
           (mask & BASELINE_TEMP_MASK) != 0U;
}

static bool plausible(unsigned i, float x)
{
    if (!isfinite(x)) { return false; }
    switch (i)
    {
        case CH_SHT_TEMP_C: case CH_SCD_TEMP_C: return x >= -45.0f && x <= 130.0f;
        case CH_SHT_RH_PCT: case CH_SCD_RH_PCT: return x >= 0.0f && x <= 100.0f;
        case CH_VOC_RAW: case CH_NOX_RAW: return x >= 0.0f && x <= 65535.0f;
        default: return x >= 0.0f && x <= 1000000.0f;
    }
}

static bool usable(const SensorSample *s, unsigned i, uint32_t now)
{
    /* Raw SGP channels can provide provisional references, not full-spec gas indices. */
    const bool quality_ok = s->quality == SAMPLE_VALID ||
        (s->quality == SAMPLE_DEGRADED && (i == CH_VOC_RAW || i == CH_NOX_RAW));
    return quality_ok && plausible(i, s->value) &&
           elapsed_ms(now, s->sample_ms) <= phoenix_channel_config[i].stale_ms;
}

void baseline_init(BaselineManager *m, uint32_t sensor_identity)
{
    if (m == NULL) { return; }
    memset(m, 0, sizeof(*m));
    m->identity = sensor_identity;
    m->mode = BASELINE_BOOT_OBSERVE;
}

static void stop_collection(BaselineManager *m)
{
    m->collecting = false;
    memset(m->count, 0, sizeof(m->count));
    m->degraded_mask = 0U;
}

static void freeze(BaselineManager *m)
{
    if (!m->event_latched)
    {
        m->event = m->adaptive.valid_mask != 0U ? m->adaptive : m->stored;
        m->event_latched = true;
    }
    stop_collection(m);
    m->recovery_pending = true;
    m->local_qualified = false;
    m->mode = BASELINE_FROZEN_EVENT;
}

static void collect(BaselineManager *m, const SensorSnapshot *raw,
                    uint32_t fresh, uint32_t now)
{
    for (unsigned i = 0U; i < CH_COUNT; ++i)
    {
        const SensorSample *s = &raw->channel[i];
        if (!usable(s, i, now) || (m->count[i] != 0U && m->epoch[i] != s->epoch))
        {
            m->count[i] = 0U;
            m->degraded_mask &= ~bit(i);
        }
        if (!usable(s, i, now) || (fresh & bit(i)) == 0U) { continue; }
        if (m->count[i] != 0U)
        {
            const uint32_t dt = elapsed_ms(s->sample_ms, m->last_sample_ms[i]);
            if (dt == 0U || dt >= UINT32_C(0x80000000)) { continue; }
            if (dt > phoenix_channel_config[i].stale_ms)
            { m->count[i] = 0U; m->degraded_mask &= ~bit(i); }
        }
        if (m->count[i] >= BASELINE_POINTS) { continue; }
        if (m->count[i] == 0U) { m->first_sample_ms[i] = s->sample_ms; }
        m->epoch[i] = s->epoch;
        m->last_sample_ms[i] = s->sample_ms;
        m->observations[i][m->count[i]++] = s->value;
        if (s->quality == SAMPLE_DEGRADED) { m->degraded_mask |= bit(i); }
    }
}

static float median(float *values, unsigned n)
{
    /* Only 61 points at most, so a simple bounded insertion sort is enough. */
    for (unsigned i = 1U; i < n; ++i)
    {
        const float value = values[i];
        unsigned j = i;
        while (j > 0U && values[j-1U] > value)
        { values[j] = values[j-1U]; --j; }
        values[j] = value;
    }
    return n % 2U != 0U ? values[n/2U] :
           0.5f * (values[n/2U-1U] + values[n/2U]);
}

static BaselineReference qualify(const BaselineManager *m)
{
    BaselineReference ref = {0};
    for (unsigned i = 0U; i < CH_COUNT; ++i)
    {
        const bool slow = i == CH_CO2_PPM || i == CH_SCD_TEMP_C || i == CH_SCD_RH_PCT;
        const unsigned n = m->count[i];
        if (n < (slow ? BASELINE_MIN_SLOW_COUNT : BASELINE_MIN_FAST_COUNT) ||
            elapsed_ms(m->last_sample_ms[i], m->first_sample_ms[i]) < BASELINE_MIN_SPAN_MS)
        { continue; }
        float values[BASELINE_POINTS];
        memcpy(values, m->observations[i], n * sizeof(float));
        const float center = median(values, n);
        const BaselineChannelConfig *cfg = &baseline_channel_config[i];
        if (values[n-1U] - values[0] > cfg->max_clean_span) { continue; }
        for (unsigned j = 0U; j < n; ++j) { values[j] = fabsf(values[j] - center); }
        ref.center[i] = center;
        ref.sigma[i] = fmaxf(cfg->noise_floor, 1.4826f * median(values, n));
        ref.count[i] = n;
        ref.valid_mask |= bit(i);
        ref.degraded_mask |= m->degraded_mask & bit(i);
    }
    return ref;
}

static bool within_anchor(const BaselineReference *anchor, unsigned i, float value)
{
    return (anchor->valid_mask & bit(i)) != 0U &&
           fabsf(value - anchor->center[i]) <= baseline_channel_config[i].max_reference_shift;
}

static uint32_t matching_channels(const BaselineManager *m, const SensorSnapshot *raw,
                                  uint32_t now)
{
    uint32_t mask = 0U;
    for (unsigned i = 0; i < CH_COUNT; ++i)
    {
        const SensorSample *s = &raw->channel[i];
        if (usable(s, i, now) && within_anchor(&m->commissioning, i, s->value) &&
            fabsf(s->value - m->commissioning.center[i]) <= baseline_channel_config[i].max_clean_span)
            mask |= bit(i);
    }
    return mask;
}

bool baseline_matches_reference(const BaselineManager *m, const SensorSnapshot *raw, uint32_t now)
{
    if (!m || !raw) return false;
    return enough(matching_channels(m, raw, now) & ~m->commissioning.degraded_mask);
}

static void resume_reference(BaselineManager *m, const SensorSnapshot *raw, uint32_t now)
{
    uint32_t mask = matching_channels(m, raw, now);
    if (!enough(mask & ~m->commissioning.degraded_mask)) { freeze(m); return; }
    m->adaptive = m->commissioning;
    m->adaptive.valid_mask &= mask;
    m->adaptive.degraded_mask &= mask;
    for (unsigned i = 0; i < CH_COUNT; ++i)
    {
        if ((mask & bit(i)) == 0U) continue;
        m->epoch[i] = raw->channel[i].epoch;
        m->last_sample_ms[i] = raw->channel[i].sample_ms;
    }
    m->local_qualified = true;
    m->recovery_pending = false;
    m->event_latched = false;
    stop_collection(m);
    m->mode = BASELINE_ADAPT_CLEAR;
}

static void finish_qualification(BaselineManager *m)
{
    BaselineReference candidate = qualify(m);
    if (m->commissioning.valid_mask != 0U)
    {
        /* Changing locations does not erase the original clean-air anchor. */
        for (unsigned i = 0U; i < CH_COUNT; ++i)
        {
            if (!within_anchor(&m->commissioning, i, candidate.center[i]))
            { candidate.valid_mask &= ~bit(i); candidate.degraded_mask &= ~bit(i); }
        }
    }
    if (!enough(candidate.valid_mask) || m->identity == 0U)
    {
        stop_collection(m);
        m->mode = BASELINE_UNQUALIFIED;
        m->local_qualified = false;
        return;
    }
    if (m->commissioning.valid_mask == 0U) { m->commissioning = candidate; }
    m->stored = candidate;
    m->adaptive = candidate;
    ++m->sequence;
    m->dirty = true;
    m->event_latched = false;
    m->local_qualified = true;
    m->recovery_pending = false;
    stop_collection(m);
    m->mode = BASELINE_ADAPT_CLEAR;
}

static void adapt(BaselineManager *m, const SensorSnapshot *raw,
                  uint32_t fresh, uint32_t now)
{
    uint32_t available = m->adaptive.valid_mask;
    /* Check everything before modifying any reference. A slow drift or an
     * unexpected epoch change should not be learned as normal. */
    for (unsigned i = 0U; i < CH_COUNT; ++i)
    {
        if ((available & bit(i)) == 0U) { continue; }
        const SensorSample *s = &raw->channel[i];
        if (!usable(s, i, now) || s->epoch != m->epoch[i])
        { available &= ~bit(i); continue; }
        if (!within_anchor(&m->commissioning, i, s->value) ||
            fabsf(s->value - m->adaptive.center[i]) > baseline_channel_config[i].max_clean_span)
        { available &= ~bit(i); }
    }
    if (!enough(available)) { freeze(m); m->local_qualified = false; return; }
    for (unsigned i = 0U; i < CH_COUNT; ++i)
    {
        if ((available & fresh & bit(i)) == 0U) { continue; }
        const SensorSample *s = &raw->channel[i];
        const uint32_t dt = elapsed_ms(s->sample_ms, m->last_sample_ms[i]);
        if (dt == 0U || dt >= UINT32_C(0x80000000)) { continue; }
        if (dt > phoenix_channel_config[i].stale_ms)
        { freeze(m); m->local_qualified = false; return; }
    }
    m->adaptive.valid_mask = available;
    m->adaptive.degraded_mask &= available;
    for (unsigned i = 0U; i < CH_COUNT; ++i)
    {
        if ((available & fresh & bit(i)) == 0U) { continue; }
        const SensorSample *s = &raw->channel[i];
        const uint32_t dt = elapsed_ms(s->sample_ms, m->last_sample_ms[i]);
        if (dt == 0U || dt >= UINT32_C(0x80000000)) { continue; }
        const float alpha = 1.0f - expf(-(float)dt * 0.001f / baseline_channel_config[i].tau_s);
        m->adaptive.center[i] += alpha * (s->value - m->adaptive.center[i]);
        m->last_sample_ms[i] = s->sample_ms;
        if (s->quality == SAMPLE_DEGRADED) { m->adaptive.degraded_mask |= bit(i); }
    }
    m->mode = BASELINE_ADAPT_CLEAR;
}

bool baseline_step(BaselineManager *m, const SensorSnapshot *raw,
                   uint32_t fresh_mask, uint32_t now_ms, BaselinePermission permission)
{
    if (m == NULL || raw == NULL) { return false; }
    if (permission == BASELINE_REUSE_REFERENCE)
    {
        if (m->clock_started && elapsed_ms(now_ms, m->last_frame_ms) >= UINT32_C(0x80000000)) return false;
        resume_reference(m, raw, now_ms);
        m->last_frame_ms = now_ms;
        m->clock_started = true;
        return true;
    }
    if (m->clock_started)
    {
        const uint32_t dt = elapsed_ms(now_ms, m->last_frame_ms);
        if (dt >= UINT32_C(0x80000000)) { return false; }
        /* Suspicion/fault must revoke permission even between 1 Hz frames. */
        if (permission != BASELINE_VERIFIED_CLEAN && permission != BASELINE_MONITOR_CLEAR)
        { freeze(m); return true; }
        if (dt < HISTORY_PERIOD_MS) { return false; }
        if (dt >= BASELINE_MAX_FRAME_GAP_MS)
        { freeze(m); m->local_qualified = false; }
    }
    m->clock_started = true;
    m->last_frame_ms = now_ms;
    if (permission == BASELINE_SUSPECT || permission == BASELINE_CRITICAL_FAULT)
    { freeze(m); return true; }
    if (permission != BASELINE_VERIFIED_CLEAN && permission != BASELINE_MONITOR_CLEAR)
    { freeze(m); return true; }
    if (m->local_qualified && !m->recovery_pending)
    { adapt(m, raw, fresh_mask, now_ms); return true; }
    /* A clear detector flag alone cannot establish a new clean-air reference. */
    if (permission != BASELINE_VERIFIED_CLEAN)
    {
        stop_collection(m);
        m->mode = m->recovery_pending ? BASELINE_RECOVERY_HOLD : BASELINE_UNQUALIFIED;
        return true;
    }
    if (!m->collecting) { m->collecting = true; m->start_ms = now_ms; }
    m->mode = m->recovery_pending ? BASELINE_RECOVERY_HOLD : BASELINE_CLEAN_QUALIFY;
    collect(m, raw, fresh_mask, now_ms);
    if (elapsed_ms(now_ms, m->start_ms) >= BASELINE_QUALIFY_MS) { finish_qualification(m); }
    return true;
}
