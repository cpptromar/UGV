#include "fire_detector.h"
#include "detector_config.h"
#include "baseline_config.h"
#include <math.h>
#include <string.h>

static bool good(FeatureValue v)
{
    return v.valid && !v.degraded && isfinite(v.value);
}

static bool above(FeatureValue v, float limit)
{
    return v.valid && isfinite(v.value) && v.value >= limit;
}

static bool usable_channel(const FireFeatures *f, PhoenixChannel ch)
{
    return f->channel[ch].raw.valid && isfinite(f->channel[ch].raw.value);
}

/* Check all qualified anchors. A slowly adapting reference cannot hide
 * a change from the commissioning or frozen event reference. */
static bool delta(const FireFeatures *f, PhoenixChannel ch, float limit,
                  float direction, bool allow_degraded)
{
    for (unsigned i = 0U; i < FEATURE_REFERENCES; ++i)
    {
        const ReferenceFeatures *r = &f->channel[ch].reference[i];
        if (r->raw_delta.valid && r->raw_z.valid &&
            (allow_degraded || (!r->raw_delta.degraded && !r->raw_z.degraded)) &&
            isfinite(r->raw_delta.value) && isfinite(r->raw_z.value) &&
            direction * r->raw_delta.value >= limit &&
            direction * r->raw_z.value >= DETECTOR_Z_MIN) { return true; }
    }
    return false;
}

static bool trend(const FireFeatures *f, PhoenixChannel ch, float limit)
{
    /* 20 s window is also usable for the slower CO2 channel. */
    return above(f->channel[ch].trend[1].slope_per_s, limit);
}

static bool absolute_warning(const FireFeatures *f)
{
    return (good(f->channel[CH_CO_PPM].raw) && above(f->channel[CH_CO_PPM].raw, DETECTOR_CO_ABS)) ||
           above(f->channel[CH_PM25].raw, DETECTOR_PM_ABS) ||
           above(f->channel[CH_CO2_PPM].raw, DETECTOR_CO2_ABS) ||
           above(f->channel[CH_SHT_TEMP_C].raw, DETECTOR_TEMP_ABS) ||
           above(f->channel[CH_SCD_TEMP_C].raw, DETECTOR_TEMP_ABS);
}

static bool enough_reference(const BaselineManager *b)
{
    const uint32_t mask = b->commissioning.valid_mask & ~b->commissioning.degraded_mask;
    return (mask & BASELINE_REQUIRED_MASK) == BASELINE_REQUIRED_MASK &&
           (mask & BASELINE_TEMP_MASK) != 0U;
}

static bool clear_health(const FireFeatures *f)
{
    return good(f->channel[CH_CO_PPM].raw) && good(f->channel[CH_CO2_PPM].raw) &&
           good(f->channel[CH_PM25].raw) &&
           (good(f->channel[CH_SHT_TEMP_C].raw) || good(f->channel[CH_SCD_TEMP_C].raw));
}

/* Count independently available measurement families; PM is not mandatory
 * for monitoring. Clear-air qualification remains unchanged. */
static bool enough_health(const FireFeatures *f)
{
    const bool pm = usable_channel(f, CH_PM25) || f->channel[CH_PM25].quality == SAMPLE_OVERRANGE;
    const bool carbon = usable_channel(f, CH_CO_PPM) || usable_channel(f, CH_CO2_PPM);
    const bool heat = usable_channel(f, CH_SHT_TEMP_C) || usable_channel(f, CH_SCD_TEMP_C);
    const bool gas = usable_channel(f, CH_VOC_RAW) || usable_channel(f, CH_NOX_RAW);
    return (unsigned)pm + (unsigned)carbon + (unsigned)heat + (unsigned)gas >= 2U;
}

static bool range_high(const FireFeatures *f, PhoenixChannel ch)
{
    return f->channel[ch].quality == SAMPLE_OVERRANGE;
}

static bool carbon_co(const FireFeatures *f)
{
    return range_high(f, CH_CO_PPM) ||
           above(f->channel[CH_CO_PPM].raw, DETECTOR_CO_NOMINAL + DETECTOR_CO_DELTA) ||
           delta(f, CH_CO_PPM, DETECTOR_CO_DELTA, 1.0f, true) ||
           trend(f, CH_CO_PPM, DETECTOR_CO_SLOPE);
}
static bool carbon_co2(const FireFeatures *f)
{
    return range_high(f, CH_CO2_PPM) ||
           above(f->channel[CH_CO2_PPM].raw, DETECTOR_CO2_ABS) ||
           delta(f, CH_CO2_PPM, DETECTOR_CO2_DELTA, 1.0f, true) ||
           trend(f, CH_CO2_PPM, DETECTOR_CO2_SLOPE);
}
static bool particle_evidence(const FireFeatures *f)
{
    return range_high(f, CH_PM25) || above(f->channel[CH_PM25].raw, DETECTOR_PM_ABS) ||
           delta(f, CH_PM25, DETECTOR_PM_DELTA, 1.0f, true) ||
           trend(f, CH_PM25, DETECTOR_PM_SLOPE);
}
static bool heat_evidence(const FireFeatures *f, PhoenixChannel ch)
{
    return above(f->channel[ch].raw, DETECTOR_TEMP_ABS) ||
           delta(f, ch, DETECTOR_TEMP_DELTA, 1.0f, true) ||
           trend(f, ch, DETECTOR_TEMP_SLOPE);
}
static uint32_t evidence(const FireFeatures *f, bool reactive_index, bool index_ready)
{
    uint32_t flags = 0U;
    const bool co = carbon_co(f), co2 = carbon_co2(f);
    if (co || co2) flags |= EVIDENCE_CARBON;
    if (particle_evidence(f)) flags |= EVIDENCE_PM;
    if (heat_evidence(f, CH_SHT_TEMP_C) || heat_evidence(f, CH_SCD_TEMP_C))
        flags |= EVIDENCE_HEAT;
    /* Indices and raw changes support suspicion; neither identifies fuel. */
    const bool raw_change = delta(f, CH_VOC_RAW, DETECTOR_VOC_DELTA, -1.0f, true) ||
                            delta(f, CH_NOX_RAW, DETECTOR_NOX_DELTA, 1.0f, true);
    if (reactive_index || (raw_change && (!index_ready || (flags & 7U) != 0U)))
        flags |= EVIDENCE_REACTIVE;
    if (co2 && !co && (flags & (EVIDENCE_PM | EVIDENCE_HEAT | EVIDENCE_REACTIVE)) == 0U)
    { flags |= HINT_CO2_ONLY; }
    if ((flags & 15U) == EVIDENCE_REACTIVE) { flags |= HINT_VOC_ONLY; }
    if ((flags & 15U) == EVIDENCE_PM && good(f->particles.pm25_fraction) &&
        f->particles.pm25_fraction.value < 0.5f) { flags |= HINT_DUST; }
    if ((flags & EVIDENCE_PM) != 0U &&
        (delta(f, CH_SHT_RH_PCT, DETECTOR_RH_DELTA, 1.0f, false) ||
         delta(f, CH_SCD_RH_PCT, DETECTOR_RH_DELTA, 1.0f, false))) { flags |= HINT_HUMIDITY; }
    if (co && co2 && (flags & EVIDENCE_PM) != 0U) { flags |= HINT_EXHAUST_OR_FIRE; }
    return flags;
}

/* Low-particle combustion candidate: carbon + temperature, with no
 * requirement for particulate rise. Isolated VOC or CO2 is not enough.
 * This is a provisional detection rule, not a validated alarm threshold. */
static bool corroborates(uint32_t families)
{
    return ((families & EVIDENCE_PM) &&
            (families & (EVIDENCE_CARBON | EVIDENCE_HEAT | EVIDENCE_REACTIVE))) ||
           ((families & (EVIDENCE_CARBON | EVIDENCE_HEAT)) ==
            (EVIDENCE_CARBON | EVIDENCE_HEAT));
}

void fire_detector_init(FireDetector *d)
{
    if (d == NULL) { return; }
    memset(d, 0, sizeof(*d));
    d->decision.state = DETECTOR_PREPARING;
    d->decision.permission = BASELINE_UNKNOWN;
}

bool fire_detector_step(FireDetector *d, const FireFeatures *f,
                        const BaselineManager *b, DetectorInputs in)
{
    if (d == NULL || f == NULL || b == NULL) { return false; }
    const uint32_t now = f->frame_ms;
    const uint32_t dt = elapsed_ms(now, d->last_ms);
    if (d->started && (dt < HISTORY_PERIOD_MS || dt >= UINT32_C(0x80000000))) { return false; }
    const bool gap = d->started && dt >= 2U * HISTORY_PERIOD_MS;
    const bool health = enough_health(f);
    const bool fully_qualified = clear_health(f);
    const bool reference = enough_reference(b);
    uint32_t flags = evidence(f, in.reactive_index, in.gas_index_ready);
    if (absolute_warning(f)) { flags |= REASON_ABSOLUTE; }
    for (unsigned i = 0U; i < CH_COUNT; ++i)
    { if (f->channel[i].quality == SAMPLE_OVERRANGE) { flags |= REASON_OVERRANGE; } }
    if (!health) { flags |= REASON_INSUFFICIENT_HEALTH; }
    if (!reference) { flags |= REASON_NO_REFERENCE; }
    if (gap) { flags |= REASON_GAP; }
    if (in.critical_fault) { flags |= REASON_CRITICAL_FAULT; }
    const uint32_t families = flags & 15U;
    const bool suspect = families != 0U || (flags & (REASON_ABSOLUTE | REASON_OVERRANGE)) != 0U;
    /* An overrange response is qualitative evidence, not a valid concentration.
     * Report corroborated smoke with carbon, heat or reactive gas even if another sensor is lost.
     * Health/reference flags remain visible; classification still requires both. */
    const bool corroborated = corroborates(families);
    d->started = true;
    d->last_ms = now;
    d->decision.reasons = flags;
    d->decision.families = families;
    d->decision.permission = BASELINE_UNKNOWN;
    d->decision.confirming_ms = 0U;
    if (gap || in.critical_fault || !corroborated)
    { d->confirming = false; d->fresh_confirmation = 0U; }
    if (gap || in.critical_fault || !fully_qualified || suspect || in.preparing || (!in.clean_authorized && !in.reference_return))
    { d->quiet = false; }
    if (suspect) { d->decision.event_active = true; }
    if (in.critical_fault || gap)
    {
        d->decision.state = DETECTOR_FAULT;
        d->decision.permission = BASELINE_CRITICAL_FAULT;
        d->decision.event_active = true;
    }
    else if (suspect)
    {
        d->decision.state = DETECTOR_SUSPECT;
        d->decision.permission = BASELINE_SUSPECT;
        if (corroborated)
        {
            if (!d->confirming)
            {
                d->confirming = true;
                d->confirmation_start_ms = now;
                d->fresh_confirmation = 0U;
            }
            else
            {
                if ((f->channel[CH_CO_PPM].fresh && carbon_co(f)) ||
                    (f->channel[CH_CO2_PPM].fresh && carbon_co2(f)))
                    d->fresh_confirmation |= EVIDENCE_CARBON;
                if (f->channel[CH_PM25].fresh && particle_evidence(f))
                    d->fresh_confirmation |= EVIDENCE_PM;
                if ((f->channel[CH_SHT_TEMP_C].fresh && heat_evidence(f, CH_SHT_TEMP_C)) ||
                    (f->channel[CH_SCD_TEMP_C].fresh && heat_evidence(f, CH_SCD_TEMP_C)))
                    d->fresh_confirmation |= EVIDENCE_HEAT;
                if ((families & EVIDENCE_REACTIVE) &&
                    (f->channel[CH_VOC_RAW].fresh || f->channel[CH_NOX_RAW].fresh))
                    d->fresh_confirmation |= EVIDENCE_REACTIVE;
                d->fresh_confirmation &= families;
            }
            d->decision.confirming_ms = elapsed_ms(now, d->confirmation_start_ms);
            if (d->decision.confirming_ms >= DETECTOR_CONFIRM_MS &&
                corroborates(d->fresh_confirmation))
            { d->decision.state = DETECTOR_FIRE_EVIDENCE; }
        }
    }
    else if (in.preparing) { d->decision.state = DETECTOR_PREPARING; }
    else if (d->decision.event_active || b->recovery_pending)
    {
        d->decision.state = DETECTOR_RECOVERY;
        /* A quiet signal is not permission to learn a new baseline.
         * Reuse a matching original reference after a continuous quiet minute. */
        if (fully_qualified && (in.clean_authorized || in.reference_return))
        {
            if (!d->quiet) { d->quiet = true; d->quiet_start_ms = now; }
            if (in.clean_authorized) d->decision.permission = BASELINE_VERIFIED_CLEAN;
            if (elapsed_ms(now, d->quiet_start_ms) >= DETECTOR_QUIET_MS)
            {
                if (in.reference_return && !in.clean_authorized)
                {
                    d->decision.permission = BASELINE_REUSE_REFERENCE;
                    d->decision.event_active = false;
                    d->decision.state = DETECTOR_CLEAR;
                }
                else if (b->local_qualified && !b->recovery_pending)
                { d->decision.event_active = false; d->decision.state = DETECTOR_CLEAR; }
            }
        }
    }
    else if (reference && b->local_qualified && fully_qualified)
    {
        d->decision.state = DETECTOR_CLEAR;
        d->decision.permission = BASELINE_MONITOR_CLEAR;
    }
    else
    {
        d->decision.state = DETECTOR_UNQUALIFIED;
        if (in.clean_authorized && fully_qualified) { d->decision.permission = BASELINE_VERIFIED_CLEAN; }
    }
    return true;
}
