#include "fire_classifier.h"
#include "classifier_config.h"
#include "detector_config.h"
#include <math.h>
#include <string.h>

static bool good(FeatureValue v)
{
    return v.valid && !v.degraded && isfinite(v.value);
}

static CombustionPattern characterize(const FireFeatures *f, uint32_t families)
{
    CombustionPattern p = {0};
    p.gas_ratio_available = f->gas_ratio_mature && good(f->co_co2_observed_ratio) &&
                            f->co_co2_observed_ratio.value >= 0.0f;
    if (p.gas_ratio_available)
    {
        p.co_dominant = f->co_co2_observed_ratio.value >= CLASS_RATIO_HIGH;
        p.co2_dominant = f->co_co2_observed_ratio.value <= CLASS_RATIO_LOW;
    }
    p.thermal_particle = (families & (EVIDENCE_HEAT | EVIDENCE_PM)) ==
                                     (EVIDENCE_HEAT | EVIDENCE_PM);
    return p;
}

static bool context_current(const ClassContext *x, const FeatureEvent *event, uint32_t now)
{
    return x != NULL && x->verified && x->fire_source_confirmed && event->active &&
           x->event_start_ms == event->start_ms &&
           elapsed_ms(now, x->observed_ms) <= CLASS_CONTEXT_MAX_AGE_MS &&
           elapsed_ms(x->observed_ms, event->start_ms) < UINT32_C(0x80000000) &&
           (unsigned)x->fuel <= (unsigned)FUEL_COOKING_MEDIA &&
           (unsigned)x->electrical <= (unsigned)ELECTRICAL_ENERGIZED;
}

static PhoenixOutput context_class(const ClassContext *x)
{
    if (x->electrical == ELECTRICAL_ENERGIZED)
    {
        /* Mixed energized metal/oil hazards are outside this prototype. */
        if (x->fuel == FUEL_COMBUSTIBLE_METAL || x->fuel == FUEL_COOKING_MEDIA)
        { return PHOENIX_INACTIVE; }
        return PHOENIX_CLASS_C;
    }
    if (x->electrical != ELECTRICAL_NOT_ENERGIZED) { return PHOENIX_INACTIVE; }
    switch (x->fuel)
    {
        case FUEL_SOLID: return PHOENIX_CLASS_A;
        case FUEL_FLAMMABLE_LIQUID_GAS: return PHOENIX_CLASS_B;
        case FUEL_COMBUSTIBLE_METAL: return PHOENIX_CLASS_D;
        case FUEL_COOKING_MEDIA: return PHOENIX_CLASS_K;
        case FUEL_UNKNOWN: default: return PHOENIX_INACTIVE;
    }
}

static void reset_pending(FireClassifier *c)
{
    c->pending = PHOENIX_INACTIVE;
    c->fresh_families = 0U;
    c->decision.persistence_ms = 0U;
}

void fire_classifier_init(FireClassifier *c)
{
    if (c != NULL) { memset(c, 0, sizeof(*c)); }
}

bool fire_classifier_step(FireClassifier *c, const PhoenixMonitor *m,
                          const ClassContext *x)
{
    if (c == NULL) { return false; }
    memset(&c->decision, 0, sizeof(c->decision));
    if (m == NULL || !m->detector.started || m->features.frame_ms != m->detector.last_ms)
    { reset_pending(c); c->decision.reasons = CLASS_REASON_HEALTH; return false; }
    const FireFeatures *f = &m->features;
    const DetectorDecision *d = &m->detector.decision;
    const uint32_t now = f->frame_ms;
    const uint32_t dt = elapsed_ms(now, c->last_ms);
    if (c->started && (dt < HISTORY_PERIOD_MS || dt >= UINT32_C(0x80000000)))
    { reset_pending(c); c->decision.reasons = CLASS_REASON_GAP; return false; }
    const bool gap = c->started && dt >= 2U * HISTORY_PERIOD_MS;
    if (gap || c->event_start_ms != m->event.start_ms) { reset_pending(c); }
    c->started = true;
    c->last_ms = now;
    c->event_start_ms = m->event.start_ms;
    c->decision.pattern = characterize(f, d->families);
    if (gap) { c->decision.reasons |= CLASS_REASON_GAP; }
    if (d->state != DETECTOR_FIRE_EVIDENCE || !m->event.active)
    { c->decision.reasons |= CLASS_REASON_NO_DETECTION; }
    if ((d->reasons & (REASON_INSUFFICIENT_HEALTH | REASON_CRITICAL_FAULT |
                       REASON_OVERRANGE | REASON_GAP | REASON_NO_REFERENCE |
                       REASON_BASELINE_GUARD)) != 0U ||
        !good(f->channel[CH_CO_PPM].raw) || !good(f->channel[CH_CO2_PPM].raw) ||
        !good(f->channel[CH_PM25].raw) ||
        (!good(f->channel[CH_SHT_TEMP_C].raw) && !good(f->channel[CH_SCD_TEMP_C].raw)))
    { c->decision.reasons |= CLASS_REASON_HEALTH; }
    if ((d->families & (EVIDENCE_CARBON | EVIDENCE_PM)) != (EVIDENCE_CARBON | EVIDENCE_PM))
    { c->decision.reasons |= CLASS_REASON_NO_DETECTION; }
    const bool detected = c->decision.reasons == 0U;
    if (detected)
    {
        for (unsigned i = 0U; i < CLASS_COUNT; ++i)
        { c->decision.score[i] = CLASS_DETECTION_WEIGHT; }
        /* Pattern scores are weak hints, not material identification. */
        if (c->decision.pattern.co_dominant) { c->decision.score[0] += CLASS_PATTERN_WEIGHT; }
        if (c->decision.pattern.co2_dominant)
        { c->decision.score[1] += CLASS_PATTERN_WEIGHT; c->decision.score[4] += CLASS_PATTERN_WEIGHT; }
        if (c->decision.pattern.thermal_particle) { c->decision.score[3] += CLASS_PATTERN_WEIGHT; }
    }
    const bool current = context_current(x, &m->event, now);
    PhoenixOutput candidate = PHOENIX_INACTIVE;
    if (!current) { c->decision.reasons |= CLASS_REASON_NO_CONTEXT; }
    else if (x->conflicting_sources) { c->decision.reasons |= CLASS_REASON_CONFLICT; }
    else
    {
        candidate = context_class(x);
        if (candidate == PHOENIX_INACTIVE) { c->decision.reasons |= CLASS_REASON_NO_CONTEXT; }
    }
    if (!current && (d->reasons & (HINT_EXHAUST_OR_FIRE | HINT_HUMIDITY | HINT_DUST |
                                   HINT_VOC_ONLY | HINT_CO2_ONLY)) != 0U)
    { c->decision.reasons |= CLASS_REASON_NUISANCE; }
    if (c->decision.reasons != 0U) { reset_pending(c); return true; }
    const unsigned index = (unsigned)candidate - (unsigned)PHOENIX_CLASS_A;
    c->decision.eligible_mask = UINT32_C(1) << index;
    c->decision.score[index] += CLASS_CONTEXT_WEIGHT;
    float runner = 0.0f;
    for (unsigned i = 0U; i < CLASS_COUNT; ++i)
    { if (i != index && c->decision.score[i] > runner) { runner = c->decision.score[i]; } }
    if (c->decision.score[index] < CLASS_SCORE_MIN || c->decision.score[index] - runner < CLASS_MARGIN_MIN)
    { reset_pending(c); c->decision.reasons |= CLASS_REASON_MARGIN; return true; }
    if (c->pending != candidate)
    { reset_pending(c); c->pending = candidate; c->pending_since_ms = now; }
    else
    {
        if (f->channel[CH_CO_PPM].fresh || f->channel[CH_CO2_PPM].fresh)
        { c->fresh_families |= EVIDENCE_CARBON; }
        if (f->channel[CH_PM25].fresh) { c->fresh_families |= EVIDENCE_PM; }
    }
    c->decision.persistence_ms = elapsed_ms(now, c->pending_since_ms);
    if (c->decision.persistence_ms >= CLASS_CONFIRM_MS &&
        c->fresh_families == (EVIDENCE_CARBON | EVIDENCE_PM))
    { c->decision.advisory_class = candidate; }
    else { c->decision.reasons |= CLASS_REASON_PERSISTENCE; }
    return true;
}
