#include "feature_engine.h"
#include "feature_config.h"
#include "baseline_config.h"
#include <math.h>
#include <string.h>

static uint32_t bit(unsigned i) { return UINT32_C(1) << i; }

static FeatureValue value_of(float x, bool degraded)
{
    FeatureValue v = {0};
    if (isfinite(x)) { v = (FeatureValue){x, true, degraded}; }
    return v;
}

static bool usable(const SensorSample *s, unsigned ch, uint32_t now)
{
    if (!sample_usable(s->quality) || !isfinite(s->value) ||
        elapsed_ms(now, s->sample_ms) > phoenix_channel_config[ch].stale_ms)
    { return false; }
    if (ch == CH_SHT_TEMP_C || ch == CH_SCD_TEMP_C)
    { return s->value >= -45.0f && s->value <= 130.0f; }
    if (ch == CH_SHT_RH_PCT || ch == CH_SCD_RH_PCT)
    { return s->value >= 0.0f && s->value <= 100.0f; }
    if (ch == CH_VOC_RAW || ch == CH_NOX_RAW)
    { return s->value >= 0.0f && s->value <= 65535.0f; }
    if (ch >= CH_PM1 && ch <= CH_PM10)
    { return s->value >= 0.0f && s->value <= 1000.0f; }
    return s->value >= 0.0f && s->value <= 1000000.0f;
}

static bool same_sample(const SensorSample *a, const SensorSample *b)
{
    return a->sample_ms == b->sample_ms && a->epoch == b->epoch;
}

static bool ref_ok(const BaselineReference *ref, unsigned ch)
{
    return (ref->valid_mask & bit(ch)) != 0U &&
        isfinite(ref->center[ch]) && isfinite(ref->sigma[ch]) && ref->sigma[ch] > 0.0f;
}

static ReferenceFeatures compare_reference(const ChannelFeatures *c,
                                           const BaselineReference *ref, unsigned ch)
{
    ReferenceFeatures r = {0};
    if (!ref_ok(ref, ch)) { return r; }
    const bool degraded = (ref->degraded_mask & bit(ch)) != 0U;
    if (c->raw.valid)
    {
        r.raw_delta = value_of(c->raw.value - ref->center[ch], degraded || c->raw.degraded);
        if (r.raw_delta.valid)
        {
            const float sigma = fmaxf(ref->sigma[ch], baseline_channel_config[ch].noise_floor);
            r.raw_z = value_of(r.raw_delta.value / sigma, r.raw_delta.degraded);
        }
    }
    if (c->filtered.valid)
    {
        /* Baselines and their noise estimates come from raw measurements.
         * Do not interpret filtered deviations as raw standardized scores. */
        r.filtered_delta = value_of(c->filtered.value - ref->center[ch],
                                    degraded || c->filtered.degraded);
    }
    return r;
}

static TrendFeatures trend_window(const SensorHistory *h, unsigned ch,
                                  uint32_t now, uint32_t window)
{
    TrendFeatures result = {0};
    if (h->count == 0U) { return result; }
    const size_t last = (h->next + HISTORY_CAPACITY - 1U) % HISTORY_CAPACITY;
    const SensorSample *current = &h->frame[last].snapshot.channel[ch];
    if (!usable(current, ch, now)) { return result; }
    float mean_x = 0.0f, mean_t = 0.0f, cov = 0.0f, var_t = 0.0f;
    float low = 0.0f, high = 0.0f;
    uint32_t newest = 0U, oldest = 0U, previous_frame_age = 0U;
    bool degraded = current->quality == SAMPLE_DEGRADED;
    for (size_t i = 0U; i < h->count; ++i)
    {
        const size_t index = (h->next + HISTORY_CAPACITY - 1U - i) % HISTORY_CAPACITY;
        const HistoryFrame *frame = &h->frame[index];
        const uint32_t frame_age = elapsed_ms(now, frame->frame_ms);
        if (frame_age > window || (i != 0U && frame_age - previous_frame_age >= 2000U)) { break; }
        previous_frame_age = frame_age;
        const SensorSample *s = &frame->snapshot.channel[ch];
        if (!usable(s, ch, frame->frame_ms) || s->epoch != current->epoch) { break; }
        degraded = degraded || s->quality == SAMPLE_DEGRADED;
        if ((frame->fresh_mask & bit(ch)) == 0U) { continue; }
        const uint32_t age = elapsed_ms(now, s->sample_ms);
        if (age > window) { continue; }
        if (result.samples == 0U)
        { newest = age; low = high = s->value; }
        else
        {
            if (age <= oldest) { continue; }
            if (age - oldest > phoenix_channel_config[ch].stale_ms) { break; }
            low = fminf(low, s->value); high = fmaxf(high, s->value);
        }
        oldest = age;
        const float t = -(float)age * 0.001f;
        ++result.samples;
        const float n = (float)result.samples;
        const float dt = t - mean_t;
        mean_t += dt / n;
        mean_x += (s->value - mean_x) / n;
        cov += dt * (s->value - mean_x);
        var_t += dt * (t - mean_t);
    }
    if (result.samples == 0U) { return result; }
    result.span_ms = oldest - newest;
    result.mean = value_of(mean_x, degraded);
    result.minimum = value_of(low, degraded);
    result.maximum = value_of(high, degraded);
    /* Coverage gate is stricter than merely having two points for a slope. */
    result.sufficient_coverage = result.samples >= FEATURE_MIN_TREND_SAMPLES &&
        result.span_ms >= window * FEATURE_MIN_COVERAGE_PCT / 100U;
    if (result.sufficient_coverage && var_t > 0.0f)
    { result.slope_per_s = value_of(cov / var_t, degraded); }
    return result;
}

static FeatureValue ratio(FeatureValue numerator, FeatureValue denominator, float floor)
{
    if (!numerator.valid || !denominator.valid || numerator.value < 0.0f ||
        denominator.value < floor) { return (FeatureValue){0}; }
    return value_of(numerator.value / denominator.value, numerator.degraded || denominator.degraded);
}

static void particle_group(const SensorSnapshot *raw, const FireFeatures *f,
                           unsigned first, unsigned count, FeatureValue *band)
{
    /* All cumulative channels must come from the same SPS30 measurement. */
    bool degraded = false;
    float previous = 0.0f;
    for (unsigned i = 0U; i < count; ++i)
    {
        const unsigned ch = first + i;
        if (!f->channel[ch].raw.valid || !same_sample(&raw->channel[first], &raw->channel[ch]) ||
            raw->channel[ch].value < previous) { return; }
        previous = raw->channel[ch].value;
        degraded = degraded || f->channel[ch].raw.degraded;
    }
    previous = 0.0f;
    for (unsigned i = 0U; i < count; ++i)
    {
        const float v = raw->channel[first + i].value;
        band[i] = value_of(v - previous, degraded);
        previous = v;
    }
}

static void particles(const SensorSnapshot *raw, FireFeatures *f)
{
    ParticleFeatures *p = &f->particles;
    particle_group(raw, f, CH_PM1, 4U, p->mass_band);
    particle_group(raw, f, CH_NC05, 5U, p->number_band);
    if (p->mass_band[3].valid)
    {
        const FeatureValue total = f->channel[CH_PM10].raw;
        p->pm1_fraction = ratio(f->channel[CH_PM1].raw, total, FEATURE_MIN_PM_TOTAL);
        p->pm25_fraction = ratio(f->channel[CH_PM25].raw, total, FEATURE_MIN_PM_TOTAL);
        p->pm4_fraction = ratio(f->channel[CH_PM4].raw, total, FEATURE_MIN_PM_TOTAL);
        p->pm1_fraction.degraded = p->pm25_fraction.degraded = p->pm4_fraction.degraded = p->mass_band[3].degraded;
    }
    if (p->number_band[4].valid)
    {
        p->nc05_fraction = ratio(f->channel[CH_NC05].raw, f->channel[CH_NC10].raw,
                                 FEATURE_MIN_NC_TOTAL);
        p->nc05_fraction.degraded = p->number_band[4].degraded;
    }
}

static FeatureValue humidity(const SensorSnapshot *raw, const FireFeatures *f,
                             unsigned temp, unsigned rh)
{
    const FeatureValue t = f->channel[temp].raw, h = f->channel[rh].raw;
    if (!t.valid || !h.valid || !same_sample(&raw->channel[temp], &raw->channel[rh]) ||
        t.value < -40.0f || t.value > 80.0f) { return (FeatureValue){0}; }
    /* Magnus approximation for water vapor, then ideal gas conversion.
     * Below freezing this is relative to liquid water, not ice. */
    const float e_hpa = (h.value / 100.0f) * 6.112f * expf(17.62f * t.value / (243.12f + t.value));
    return value_of(216.7f * e_hpa / (273.15f + t.value), t.degraded || h.degraded);
}

static uint32_t skew(uint32_t a, uint32_t b, uint32_t now)
{
    const uint32_t age_a = elapsed_ms(now, a), age_b = elapsed_ms(now, b);
    return age_a > age_b ? age_a - age_b : age_b - age_a;
}

static void gas_ratio(const SensorSnapshot *raw, const FeatureEvent *event, FireFeatures *f)
{
    if (event == NULL || !event->active || elapsed_ms(f->frame_ms, event->start_ms) >= UINT32_C(0x80000000) || !ref_ok(&event->reference, CH_CO_PPM) ||
        !ref_ok(&event->reference, CH_CO2_PPM) ||
        skew(raw->channel[CH_CO_PPM].sample_ms, raw->channel[CH_CO2_PPM].sample_ms, f->frame_ms) > FEATURE_GAS_MAX_SKEW_MS)
    { return; }
    const ReferenceFeatures co = compare_reference(&f->channel[CH_CO_PPM], &event->reference, CH_CO_PPM);
    const ReferenceFeatures co2 = compare_reference(&f->channel[CH_CO2_PPM], &event->reference, CH_CO2_PPM);
    const float floor = fmaxf(FEATURE_MIN_CO2_DELTA_PPM, 3.0f * event->reference.sigma[CH_CO2_PPM]);
    f->co_co2_observed_ratio = ratio(co.raw_delta, co2.raw_delta, floor);
    const EventChannelFeatures *e_co = &event->channel[CH_CO_PPM];
    const EventChannelFeatures *e_co2 = &event->channel[CH_CO2_PPM];
    /* This gate requires sustained observed data. It never deconvolves sensor lag. */
    f->gas_ratio_mature = f->co_co2_observed_ratio.valid && !f->co_co2_observed_ratio.degraded &&
        event->started && elapsed_ms(f->frame_ms, event->last_frame_ms) < 2000U &&
        (event->seen_mask & (bit(CH_CO_PPM) | bit(CH_CO2_PPM))) == (bit(CH_CO_PPM) | bit(CH_CO2_PPM)) &&
        event->epoch[CH_CO_PPM] == raw->channel[CH_CO_PPM].epoch &&
        event->epoch[CH_CO2_PPM] == raw->channel[CH_CO2_PPM].epoch &&
        !e_co->positive_exposure.degraded && !e_co2->positive_exposure.degraded &&
        e_co->complete && e_co2->complete && e_co->observed_ms >= FEATURE_GAS_MIN_OBSERVATION_MS &&
        e_co2->observed_ms >= FEATURE_GAS_MIN_OBSERVATION_MS &&
        f->channel[CH_CO_PPM].trend[3].sufficient_coverage &&
        f->channel[CH_CO2_PPM].trend[3].sufficient_coverage;
}

bool feature_extract(const PhoenixPipeline *p, const SensorSnapshot *raw,
                     const BaselineManager *baseline, const FeatureEvent *event,
                     FireFeatures *out)
{
    if (out == NULL) { return false; }
    memset(out, 0, sizeof(*out));
    if (p == NULL || raw == NULL || baseline == NULL || !p->started) { return false; }
    const uint32_t now = p->last_frame_ms;
    out->frame_ms = now;
    const BaselineReference *refs[FEATURE_REFERENCES] = {&baseline->commissioning,
        &baseline->stored, &baseline->adaptive, &baseline->event};
    for (unsigned i = 0U; i < CH_COUNT; ++i)
    {
        ChannelFeatures *c = &out->channel[i];
        const SensorSample *r = &raw->channel[i], *s = &p->filtered.channel[i];
        c->quality = s->quality;
        c->age_ms = elapsed_ms(now, r->sample_ms);
        if (r->quality == SAMPLE_OVERRANGE && c->age_ms > phoenix_channel_config[i].stale_ms)
            c->quality = SAMPLE_STALE;
        if (r->quality == SAMPLE_OVERRANGE && c->age_ms <= phoenix_channel_config[i].stale_ms)
        {
            c->quality = SAMPLE_OVERRANGE;
            /* Frames are at least one second apart, so this cannot count a sample twice. */
            c->fresh = c->age_ms < HISTORY_PERIOD_MS;
        }
        if (!usable(r, i, now) || !usable(s, i, now) || !same_sample(r, s)) { continue; }
        c->raw = value_of(r->value, r->quality == SAMPLE_DEGRADED || s->quality == SAMPLE_DEGRADED);
        c->filtered = value_of(s->value, c->raw.degraded);
        c->fresh = (p->fresh_mask & bit(i)) != 0U;
        out->valid_mask |= bit(i);
        if (c->fresh) { out->fresh_mask |= bit(i); }
        if (c->raw.degraded) { out->degraded_mask |= bit(i); }
        for (unsigned j = 0U; j < FEATURE_REFERENCES; ++j)
        {
            if (j == REF_EVENT && !baseline->event_latched) { continue; }
            c->reference[j] = compare_reference(c, refs[j], i);
        }
        for (unsigned j = 0U; j < FEATURE_WINDOWS; ++j)
        { c->trend[j] = trend_window(&p->history, i, now, phoenix_windows_ms[j]); }
    }
    particles(raw, out);
    out->sht_absolute_humidity_g_m3 = humidity(raw, out, CH_SHT_TEMP_C, CH_SHT_RH_PCT);
    out->scd_absolute_humidity_g_m3 = humidity(raw, out, CH_SCD_TEMP_C, CH_SCD_RH_PCT);
    const FeatureValue a = out->channel[CH_SHT_TEMP_C].raw, b = out->channel[CH_SCD_TEMP_C].raw;
    if (a.valid && b.valid && skew(raw->channel[CH_SHT_TEMP_C].sample_ms,
        raw->channel[CH_SCD_TEMP_C].sample_ms, now) <= FEATURE_TEMP_MAX_SKEW_MS)
    { out->temperature_difference_c = value_of(a.value - b.value, a.degraded || b.degraded); }
    gas_ratio(raw, event, out);
    return true;
}

void feature_event_begin(FeatureEvent *event, const BaselineReference *reference,
                         uint32_t now, bool onset_unknown)
{
    if (event == NULL) { return; }
    memset(event, 0, sizeof(*event));
    if (reference != NULL) { event->reference = *reference; }
    event->start_ms = now;
    event->active = true;
    event->onset_unknown = onset_unknown;
    for (unsigned i = 0U; i < CH_COUNT; ++i)
    { event->channel[i].complete = ref_ok(&event->reference, i); }
}

static void update_event_channel(FeatureEvent *event, const FireFeatures *f,
                                 const SensorSnapshot *raw, unsigned i)
{
    EventChannelFeatures *c = &event->channel[i];
    const SensorSample *s = &raw->channel[i];
    const ReferenceFeatures r = compare_reference(&f->channel[i], &event->reference, i);
    if (!r.raw_delta.valid || !f->channel[i].raw.valid)
    { c->complete = false; event->seen_mask &= ~bit(i); return; }
    if (!f->channel[i].fresh || elapsed_ms(s->sample_ms, event->start_ms) >= UINT32_C(0x80000000)) { return; }
    /* VOC/NOx signed ticks are diagnostic; positive ticks do not mean more gas. */
    if (i == CH_VOC_RAW || i == CH_NOX_RAW) { c->complete = false; return; }
    const float delta = r.raw_delta.value;
    const float threshold = FEATURE_EVENT_ABOVE_SIGMA * fmaxf(event->reference.sigma[i], baseline_channel_config[i].noise_floor);
    const bool seen = (event->seen_mask & bit(i)) != 0U;
    const uint32_t dt = elapsed_ms(s->sample_ms, event->last_sample_ms[i]);
    if (seen && dt == 0U && s->epoch == event->epoch[i]) { return; }
    const bool continuous = seen && s->epoch == event->epoch[i] && dt > 0U && dt <= phoenix_channel_config[i].stale_ms;
    if (continuous)
    {
        /* Integrate only observed intervals, never repeated cached readings. */
        const float area = 0.5f * (fmaxf(event->last_delta[i], 0.0f) + fmaxf(delta, 0.0f)) * (float)dt * 0.001f;
        c->positive_exposure = value_of(c->positive_exposure.value + area,
                                        c->positive_exposure.degraded || r.raw_delta.degraded);
        if (UINT32_MAX - c->observed_ms >= dt) { c->observed_ms += dt; }
        else { c->complete = false; }
        if (event->last_delta[i] >= threshold && delta >= threshold && UINT32_MAX - c->above_ms >= dt)
        { c->above_ms += dt; }
    }
    else if (seen || elapsed_ms(s->sample_ms, event->start_ms) > phoenix_channel_config[i].stale_ms)
    { c->complete = false; }
    if (!c->peak_delta.valid || delta > c->peak_delta.value)
    { c->peak_delta = value_of(delta, r.raw_delta.degraded); }
    if (!c->crossed && delta >= threshold)
    {
        c->crossed = true;
        c->first_above_ms = elapsed_ms(s->sample_ms, event->start_ms);
        c->above_on_first_sample = !continuous;
    }
    event->seen_mask |= bit(i);
    event->last_sample_ms[i] = s->sample_ms;
    event->epoch[i] = s->epoch;
    event->last_delta[i] = delta;
}

bool feature_event_update(FeatureEvent *event, const FireFeatures *f, const SensorSnapshot *raw)
{
    if (event == NULL || f == NULL || raw == NULL || !event->active) { return false; }
    if (elapsed_ms(f->frame_ms, event->start_ms) >= UINT32_C(0x80000000)) { return false; }
    if (event->started)
    {
        const uint32_t dt = elapsed_ms(f->frame_ms, event->last_frame_ms);
        if (dt < HISTORY_PERIOD_MS || dt >= UINT32_C(0x80000000)) { return false; }
        if (dt >= 2U * HISTORY_PERIOD_MS)
        {
            event->seen_mask = 0U;
            for (unsigned i = 0U; i < CH_COUNT; ++i) { event->channel[i].complete = false; }
        }
    }
    for (unsigned i = 0U; i < CH_COUNT; ++i) { update_event_channel(event, f, raw, i); }
    event->last_frame_ms = f->frame_ms;
    event->started = true;
    return true;
}

void feature_event_end(FeatureEvent *event)
{
    if (event != NULL) { event->active = false; }
}
