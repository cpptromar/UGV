#include "field_policy.h"
#include "detector_config.h"
#include "classifier_config.h"
#include "phoenix_config.h"
#include <math.h>

/* Conservative commissioning screens, not health or fire limits. */
#define START_CO_MAX 9.0f
#define START_CO2_MAX 1200.0f
#define START_PM25_MAX 15.0f
#define START_TEMP_MIN 5.0f
#define START_TEMP_MAX 40.0f

static bool valid(const SensorSnapshot *raw, PhoenixChannel ch, uint32_t now)
{
    const SensorSample *s = &raw->channel[ch];
    return s->quality == SAMPLE_VALID && isfinite(s->value) &&
           elapsed_ms(now, s->sample_ms) <= phoenix_channel_config[ch].stale_ms;
}

static bool between(const SensorSnapshot *raw, PhoenixChannel ch,
                    uint32_t now, float low, float high)
{
    return valid(raw, ch, now) && raw->channel[ch].value >= low &&
           raw->channel[ch].value <= high;
}

void field_startup_init(FieldStartup *startup, bool fault_reset)
{
    startup->locked = fault_reset;
    startup->finished = false;
}

bool field_startup_permission(FieldStartup *startup, const SensorSnapshot *raw,
                              uint32_t now, bool preparing)
{
    if (startup->locked || startup->finished) return false;
    /* Even while preparing, a qualified abnormal reading blocks calibration. */
    const PhoenixChannel channels[] = {CH_CO_PPM, CH_CO2_PPM, CH_PM25,
                                        CH_SHT_TEMP_C, CH_SCD_TEMP_C};
    const float warnings[] = {DETECTOR_CO_ABS, DETECTOR_CO2_ABS, DETECTOR_PM_ABS,
                               DETECTOR_TEMP_ABS, DETECTOR_TEMP_ABS};
    for (unsigned i = 0U; i < sizeof(channels)/sizeof(channels[0]); ++i)
    {
        PhoenixChannel ch = channels[i];
        if (raw->channel[ch].quality == SAMPLE_OVERRANGE ||
            (valid(raw, ch, now) && raw->channel[ch].value >= warnings[i]))
            startup->locked = true;
    }
    if (preparing || startup->locked) return false;
    bool clean_candidate = between(raw, CH_CO_PPM, now, 0.0f, START_CO_MAX) &&
        between(raw, CH_CO2_PPM, now, 350.0f, START_CO2_MAX) &&
        between(raw, CH_PM25, now, 0.0f, START_PM25_MAX) &&
        (between(raw, CH_SHT_TEMP_C, now, START_TEMP_MIN, START_TEMP_MAX) ||
         between(raw, CH_SCD_TEMP_C, now, START_TEMP_MIN, START_TEMP_MAX));
    /* A missing or warming measurement delays collection; a measured
     * out-of-screen environment requires a clean-air restart. */
    if (!clean_candidate && valid(raw, CH_CO_PPM, now) && valid(raw, CH_CO2_PPM, now) &&
        valid(raw, CH_PM25, now) && (valid(raw, CH_SHT_TEMP_C, now) || valid(raw, CH_SCD_TEMP_C, now)))
        startup->locked = true;
    return clean_candidate;
}

void field_startup_observe(FieldStartup *startup, DetectorState state,
                           uint32_t reasons, bool preparing, bool frame_ok)
{
    if (startup->finished)
    {
        return; /* detector and output already reject invalid frames */
    }
    const bool strong_alert = (reasons & (EVIDENCE_CARBON | EVIDENCE_PM | EVIDENCE_HEAT |
                                 REASON_ABSOLUTE | REASON_OVERRANGE | REASON_CRITICAL_FAULT | REASON_GAP)) != 0U;
    /* A temporary isolated reactive-gas change pauses baseline collection,
     * but a significant event or processing fault requires a clean restart. */
    if (!frame_ok || state == DETECTOR_FIRE_EVIDENCE ||
        (!preparing && strong_alert && (state == DETECTOR_SUSPECT || state == DETECTOR_FAULT)))
        startup->locked = true;
    if (state == DETECTOR_CLEAR && frame_ok) startup->finished = true;
}

PhoenixOutput field_output(const FieldStartup *startup, DetectorState state,
                           bool preparing, bool qualifying, bool frame_ok)
{
    if (!frame_ok || startup->locked || state == DETECTOR_FAULT || state == DETECTOR_SUSPECT ||
        state == DETECTOR_FIRE_EVIDENCE) return PHOENIX_INACTIVE;
    if (state == DETECTOR_CLEAR && startup->finished) return PHOENIX_CLEAR;
    (void)qualifying;
    if (!startup->locked && !startup->finished && preparing)
        return PHOENIX_WARMUP;
    return PHOENIX_INACTIVE;
}

const char *field_pattern(const ClassDecision *c, const DetectorDecision *d)
{
    if (d->state != DETECTOR_FIRE_EVIDENCE && d->state != DETECTOR_SUSPECT)
        return "NO EVENT";
    if ((d->reasons & (REASON_INSUFFICIENT_HEALTH | REASON_CRITICAL_FAULT |
                       REASON_OVERRANGE | REASON_GAP)) != 0U)
    {
        if ((d->families & (EVIDENCE_CARBON | EVIDENCE_PM)) == (EVIDENCE_CARBON | EVIDENCE_PM))
            return "GAS+PM LIMITED";
        if ((d->families & (EVIDENCE_HEAT | EVIDENCE_PM)) == (EVIDENCE_HEAT | EVIDENCE_PM))
            return "HEAT+PM LIMITED";
        return "DATA LIMITED";
    }
    if (c->pattern.gas_ratio_available && d->state == DETECTOR_FIRE_EVIDENCE)
    {
        if (c->pattern.co_dominant) return "A-LIKE CO";
        if (c->pattern.co2_dominant) return "B/K-LIKE CO2";
    }
    if (c->pattern.thermal_particle) return "HEAT + PM";
    if ((d->families & (EVIDENCE_CARBON | EVIDENCE_PM)) ==
                        (EVIDENCE_CARBON | EVIDENCE_PM)) return "GAS + PM";
    return "UNRESOLVED";
}

/* Report early smoke/gas corroboration independently of class authorization.
 * A class hint is a combustion pattern, not a material identification. */
void field_report_init(FieldReport *r)
{
    *r = (FieldReport){0};
}

void field_report_step(FieldReport *r, const FireFeatures *f,
                       const DetectorDecision *d, const ClassDecision *c,
                       bool frame_ok, bool preparing, bool reactive_fresh)
{
    (void)preparing;
    r->current = false;
    if (!frame_ok ||
        (d->reasons & (REASON_CRITICAL_FAULT | REASON_GAP)) != 0U)
    {
        r->tracking = false;
        r->fresh_families = 0U;
        r->started = false;
        return;
    }
    const uint32_t now = f->frame_ms;
    if (r->started && elapsed_ms(now, r->last_ms) >= 2U * HISTORY_PERIOD_MS)
    { r->tracking = false; r->fresh_families = 0U; }
    r->started = true;
    r->last_ms = now;
    if (d->state == DETECTOR_CLEAR)
    { field_report_init(r); return; }
    const bool pm = (d->families & EVIDENCE_PM) != 0U;
    const bool gas = (d->families & EVIDENCE_REACTIVE) != 0U;
    if (pm && gas)
    {
        if (!r->tracking)
        {
            r->tracking = true;
            r->since_ms = now;
            r->fresh_families = 0U;
        }
        else
        {
            if (f->channel[CH_PM25].fresh) r->fresh_families |= EVIDENCE_PM;
            if (reactive_fresh) r->fresh_families |= EVIDENCE_REACTIVE;
        }
        if (elapsed_ms(now, r->since_ms) >= DETECTOR_REPORT_MS &&
            (r->fresh_families & (EVIDENCE_PM | EVIDENCE_REACTIVE)) ==
                (EVIDENCE_PM | EVIDENCE_REACTIVE))
        {
            if (r->kind < REPORT_POSSIBLE) r->kind = REPORT_POSSIBLE;
            r->current = true;
        }
    }
    else { r->tracking = false; r->fresh_families = 0U; }
    if (pm && r->kind == REPORT_NONE) r->kind = REPORT_SMOKE;
    if (d->state == DETECTOR_FIRE_EVIDENCE)
    {
        r->current = true;
        r->kind = REPORT_FIRE;
        (void)c;
    }
}

const char *field_report_text(const FieldReport *r, const DetectorDecision *d,
                              bool frame_ok, bool startup_locked, bool preparing)
{
    if (!frame_ok) return "NO FRAME";
    if ((d->reasons & (REASON_CRITICAL_FAULT | REASON_GAP)) != 0U) return "FAULT";
    if (r->current && d->state == DETECTOR_FIRE_EVIDENCE)
    {
        if (r->kind == REPORT_A_HINT) return "FIRE A?";
        if (r->kind == REPORT_BK_HINT) return "FIRE B/K?";
        return "FIRE UNK";
    }
    if (r->current && r->kind >= REPORT_POSSIBLE) return "FIRE?";
    /* Preserve the last significant report during intermittent evidence and
     * recovery. LAST explicitly means historical, not current confirmation. */
    if (r->kind >= REPORT_POSSIBLE)
    {
        if (r->kind == REPORT_A_HINT) return "LAST A?";
        if (r->kind == REPORT_BK_HINT) return "LAST B/K?";
        return r->kind == REPORT_POSSIBLE ? "LAST F?" : "LAST FIRE";
    }
    if ((d->families & EVIDENCE_PM) != 0U) return "SMOKE?";
    if ((d->reasons & REASON_OVERRANGE) != 0U) return "RANGE";
    if (d->families != 0U) return "GAS/HEAT";
    if (preparing) return "WARMUP";
    if (startup_locked) return "HOLD";
    switch (d->state)
    {
        case DETECTOR_CLEAR: return "CLEAR";
        case DETECTOR_RECOVERY: return "RECOVERY";
        case DETECTOR_UNQUALIFIED: return "NO REF";
        case DETECTOR_FAULT: return "FAULT";
        case DETECTOR_PREPARING: return "WARMUP";
        default: return "SUSPECT";
    }
}


/* CO/CO2 molar equivalents of published mass yields, grouped by source project. */
/* Multiple Item Transient Combustion Calorimetry */
static const float ratio_a0[] = {0.022810698f, 0.022653577f, 0.020078379f, 0.025257058f};
/* Global Burning Properties of Little Bluestem, Excelsior, and Douglas Fir */
static const float ratio_a1[] = {0.099224492f, 0.015083531f, 0.030771974f, 0.033193194f, 0.034282037f, 0.035221615f, 0.030916524f, 0.024213780f, 0.026075653f};
/* Design Fires - Residential and Office Items */
static const float ratio_a2[] = {0.014011971f, 0.025290053f};
/* Vertical Upward Flame Spread on Parallel Panels */
static const float ratio_a3[] = {0.003791308f, 0.071134559f, 0.351323709f, 0.209131580f, 0.008899283f, 0.260008643f, 0.008658889f, 0.071510076f, 0.075417653f};
/* Pool / burner fire experiments */
static const float ratio_b0[] = {0.000188544f, 0.000854733f, 0.000689757f, 0.004430787f, 0.002248389f, 0.003590195f, 0.003753599f, 0.001662331f, 0.000743178f};

static float affinity(float ratio, const float *values, unsigned n)
{
    float total = 0.0f;
    for (unsigned i = 0U; i < n; ++i)
    {
        float z = logf(ratio / values[i]) / ADVISORY_LOG_WIDTH;
        total += expf(-0.5f * z * z);
    }
    return total / (float)n;
}
#define AFF(x) affinity(ratio, (x), (unsigned)(sizeof(x)/sizeof((x)[0])))
static bool available(FeatureValue v)
{
    return v.valid && isfinite(v.value);
}
static float quality(const ChannelFeatures *c)
{
    if (available(c->raw)) return c->raw.degraded ? 0.8f : 1.0f;
    return c->quality == SAMPLE_OVERRANGE ? 0.75f : 0.0f;
}
void field_advisory_init(FieldAdvisory *a)
{
    *a = (FieldAdvisory){0};
}
static void field_advisory_evidence_step(FieldAdvisory *a, const PhoenixMonitor *m,
                         const FieldStartup *startup, bool frame_ok, bool preparing)
{
    (void)preparing;
    const FireFeatures *f = &m->features;
    const DetectorDecision *d = &m->detector.decision;
    const uint32_t now = f->frame_ms;
    a->published = PHOENIX_INACTIVE;
    a->leading = PHOENIX_INACTIVE;
    a->assessable_mask = 0U;
    a->no_fire_assessable = false;
    a->provisional_ratio = false;
    a->ratio_available = false;
    a->observed_ratio = 0.0f;
    a->ratio_status = "NO EVENT";
    for (unsigned i = 0; i < CLASS_COUNT; ++i) a->score[i] = 0.0f;
    if (!frame_ok || (d->reasons & (REASON_CRITICAL_FAULT | REASON_GAP)))
    { field_advisory_init(a); a->ratio_status = "BAD FRAME"; return; }
    const ChannelFeatures *pm = &f->channel[CH_PM25];
    const ChannelFeatures *co = &f->channel[CH_CO_PPM];
    const ChannelFeatures *co2 = &f->channel[CH_CO2_PPM];
    const bool particle = (d->families & EVIDENCE_PM) != 0U;
    const bool carbon = (d->families & EVIDENCE_CARBON) != 0U;
    const bool heat = (d->families & EVIDENCE_HEAT) != 0U;
    const bool reactive = (d->families & EVIDENCE_REACTIVE) != 0U;
    const float qp = quality(pm), qc = quality(co), q2 = quality(co2);
    /* A screened quiet startup snapshot is an explicitly provisional comparison,
     * never a commissioned baseline. Freeze on the first suspect frame. */
    if (!m->event.active && !startup->locked && d->families == 0U &&
        !(d->reasons & (REASON_ABSOLUTE | REASON_OVERRANGE)) &&
        available(co2->raw) && co2->raw.value >= 350.0f && co2->raw.value <= START_CO2_MAX &&
        available(pm->raw) && pm->raw.value <= START_PM25_MAX &&
        available(co->raw) && co->raw.value <= START_CO_MAX)
    {
        a->quiet_co2 = co2->raw.value;
        a->quiet_co2_ms = now;
        a->quiet_co2_valid = true;
    }
    if (a->quiet_co2_valid && elapsed_ms(now, a->quiet_co2_ms) > 120000U)
        a->quiet_co2_valid = false;
    /* Independent no-fire evidence index, not a probability or safe-air rating.
     * Unqualified quiet measurements cannot establish a clear state. */
    if (d->state == DETECTOR_CLEAR && startup->finished)
    {
        a->no_fire_assessable = true;
        a->no_fire_score = 100.0f;
        a->leading = a->published = PHOENIX_CLEAR;
    }
    else if (particle || carbon || heat || reactive)
    {
        a->no_fire_assessable = true;
        a->no_fire_score = fmaxf(0.0f, 100.0f - (particle ? 55.0f : 0.0f)
            - (carbon ? 25.0f : 0.0f) - (heat ? 25.0f : 0.0f)
            - (reactive ? 20.0f : 0.0f));
    }
    /* Literature A/B affinity is conditional on usable gas measurements.
     * Saturated PM is qualitative evidence, not a missing detector. */
    if (!(particle || carbon || heat || reactive)) return;
    a->ratio_status = "WAIT GAS";
    FeatureValue r = f->co_co2_observed_ratio;
    if (!available(r) && available(co->raw) && available(co2->raw))
    {
        FeatureValue d2 = co2->reference[REF_EVENT].raw_delta;
        if (!available(d2)) d2 = co2->reference[REF_COMMISSIONING].raw_delta;
        if (!available(d2)) d2 = co2->reference[REF_STORED].raw_delta;
        if (!available(d2) && a->quiet_co2_valid)
            d2 = (FeatureValue){co2->raw.value - a->quiet_co2, true, true};
        a->ratio_status = !available(d2) ? "NO CO2 REF" :
            d2.value < DETECTOR_CO2_DELTA ? "LOW CO2 RISE" :
            co->raw.value <= DETECTOR_CO_NOMINAL ? "LOW CO RISE" : "GAS TIMING";
        if (available(d2) && d2.value >= DETECTOR_CO2_DELTA &&
            co->raw.value > DETECTOR_CO_NOMINAL &&
            (co->age_ms > co2->age_ms ? co->age_ms-co2->age_ms : co2->age_ms-co->age_ms) <= 6000U)
        {
            r = (FeatureValue){(co->raw.value - DETECTOR_CO_NOMINAL)/d2.value,true,true};
            a->provisional_ratio = true;
        }
    }
    if (!available(co->raw) || !available(co2->raw)) { a->ratio_status = "GAS INVALID"; return; }
    if (!available(r) || r.value <= 0.0f) return;
    a->ratio_available = true;
    a->observed_ratio = r.value;
    a->ratio_status = "RATIO READY";
    const float ratio = r.value;
    const float aa = (AFF(ratio_a0)+AFF(ratio_a1)+AFF(ratio_a2)+AFF(ratio_a3))*0.25f;
    const float bb = AFF(ratio_b0);
    if (aa + bb < 0.01f) { a->ratio_status = "OUTSIDE DATA"; return; }
    const float reliability = fminf(qc,q2) * (f->gas_ratio_mature ? 1.0f : 0.85f)
                             * (a->provisional_ratio ? 0.7f : 1.0f);
    const float corroboration = particle ? (0.8f + 0.2f*qp) : 0.65f;
    a->score[0] = 100.0f*aa/(aa+bb)*reliability*corroboration;
    a->score[1] = 100.0f*bb/(aa+bb)*reliability*corroboration;
    a->assessable_mask = 3U;
    if (a->score[0] > a->score[1]) a->leading = PHOENIX_CLASS_A;
    else if (a->score[1] > a->score[0]) a->leading = PHOENIX_CLASS_B;
    /* No fixed score cutoff. Publish a current A-like hypothesis only when
     * supported by corroborated evidence; B/K and C/D remain unresolved. */
    if (a->leading == PHOENIX_CLASS_A && particle && (carbon || heat || reactive) &&
        ratio >= ADVISORY_A_MIN && ratio <= ADVISORY_A_MAX && ratio > ADVISORY_B_MAX &&
        !(d->reasons & (HINT_DUST | HINT_HUMIDITY)) &&
        (!a->no_fire_assessable || a->score[0] > a->no_fire_score))
        a->published = PHOENIX_CLASS_A;
}
#if PHOENIX_BENCH_RANKING
/* Diagnostic ranking, not inferred probability. Equal weights represent
 * missing class-specific information, not evidence that a class is present.
 * Keep the detector's health/commissioning policy separate and unchanged. */
static unsigned quality_code(float q)
{
    return q >= 1.0f ? 3U : q >= 0.8f ? 2U : q > 0.0f ? 1U : 0U;
}
#if PHOENIX_BENCH_PROFILES
/* Provisional response ranges from the engineering discussion, NOT published
 * ambient class measurements. Columns: delta CO, CO2, PM2.5, temperature.
 * A/B/K ranges overlap. D temperature and C fuel signature are unspecified.
 * All quantities refer to the same frozen/commissioned reference where possible.
 * A missing channel never supplies zero or negative evidence. */
typedef struct { float lo, hi; } ResponseBand;
static const ResponseBand response_bands[CLASS_COUNT][4] = {
    {{5,150},{100,1500},{100,1000},{1,15}},  /* A */
    {{0,10},{100,2000},{0,200},{1,20}},     /* B */
    {{0,0},{0,0},{0,0},{0,0}},             /* C: no chemical signature */
    {{0,5},{0,100},{10,1000},{0,0}},        /* D: weak pattern only */
    {{0,100},{50,1500},{100,1000},{1,15}}   /* K */
};
static const float profile_scale[4] = {2.0f,50.0f,10.0f,1.0f};
/* Broad soft tails: being outside an estimated range is not a rejection. */
static float band_support(float value, ResponseBand b, float floor)
{
    const float distance = fmaxf(0.0f,fmaxf(b.lo-value,value-b.hi));
    const float width = fmaxf(floor,0.5f*(b.hi-b.lo));
    return 1.0f/(1.0f+distance/width);
}
static FeatureValue profile_delta(const ChannelFeatures *c, FeatureReference ref)
{
    if (!available(c->raw) || c->quality == SAMPLE_OVERRANGE) return (FeatureValue){0};
    return c->reference[ref].raw_delta;
}
static uint32_t profile_rank(float w[CLASS_COUNT], const FireFeatures *f,
                             bool pm, bool carbon, bool heat, bool gas)
{
    if ((unsigned)pm+(unsigned)carbon+(unsigned)heat+(unsigned)gas < 2U) return 0U;
    /* Select one reference for all four dimensions; never mix baselines. */
    const FeatureReference refs[] = {REF_EVENT, REF_COMMISSIONING, REF_STORED};
    FeatureValue v[4] = {{0}};
    unsigned count = 0U, ref_id = 0U;
    for (unsigned r=0;r<sizeof(refs)/sizeof(refs[0]);++r) {
        FeatureValue candidate[4] = {
            profile_delta(&f->channel[CH_CO_PPM],refs[r]),
            profile_delta(&f->channel[CH_CO2_PPM],refs[r]),
            profile_delta(&f->channel[CH_PM25],refs[r]),
            profile_delta(&f->channel[CH_SHT_TEMP_C],refs[r])
        };
        if (!available(candidate[3])) candidate[3] = profile_delta(&f->channel[CH_SCD_TEMP_C],refs[r]);
        unsigned n=0U;
        for (unsigned i=0;i<4;++i) if (available(candidate[i])) ++n;
        if (n >= BENCH_PROFILE_MIN_CHANNELS && available(candidate[2])) {
            for (unsigned i=0;i<4;++i) v[i]=candidate[i];
            count=n; ref_id=r+1U; break;
        }
    }
    if (count < BENCH_PROFILE_MIN_CHANNELS) return 0U;
    uint32_t mask=0U;
    for (unsigned i=0;i<4;++i) if (available(v[i])) mask|=1U<<i;
    for (unsigned k=0;k<CLASS_COUNT;++k) {
        if (k==2U) continue; /* energized status cannot be sensed here */
        /* Low carbon + heat + particles is not proof of metal; restrict the
         * weak D pattern to observed quiet carbon channels, not missing ones. */
        if (k==3U && (!pm || !heat || !available(v[0]) || !available(v[1]) ||
                     v[0].value > 5.0f || v[1].value > 100.0f)) continue;
        float sum=0.0f, qsum=0.0f;
        for (unsigned i=0;i<4;++i) {
            ResponseBand b=response_bands[k][i];
            if (!available(v[i]) || b.hi<=b.lo) continue;
            /* Values slightly below baseline can be real; clip negative delta
             * only for this positive-response envelope, not in the logger. */
            const float q=v[i].degraded ? 0.5f : 1.0f;
            sum+=q*band_support(fmaxf(0.0f,v[i].value),b,profile_scale[i]);
            qsum+=q;
        }
        /* Absolute cap limits provisional influence relative to the maximum
         * A/B gas-ratio bonus. No profile can reduce a prior to zero. */
        if (qsum>0.0f) w[k]+=BENCH_PROFILE_MAX_BONUS*(qsum/4.0f)*fmaxf(0.0f,2.0f*sum/qsum-1.0f);
    }
    return mask | (ref_id<<4U);
}
#endif
static void bench_rank(FieldAdvisory *a, const PhoenixMonitor *m, bool frame_ok)
{
    const FireFeatures *f = &m->features;
    const DetectorDecision *d = &m->detector.decision;
    const bool good_frame = frame_ok && !(d->reasons & (REASON_CRITICAL_FAULT | REASON_GAP));
    const float qp = good_frame ? quality(&f->channel[CH_PM25]) : 0.0f;
    const float qc = good_frame ? quality(&f->channel[CH_CO_PPM]) : 0.0f;
    const float q2 = good_frame ? quality(&f->channel[CH_CO2_PPM]) : 0.0f;
    const float qt = good_frame ? fmaxf(quality(&f->channel[CH_SHT_TEMP_C]),
                                       quality(&f->channel[CH_SCD_TEMP_C])) : 0.0f;
    const float qg = good_frame ? fmaxf(quality(&f->channel[CH_VOC_RAW]),
                                       quality(&f->channel[CH_NOX_RAW])) : 0.0f;
    const float coverage = (qp + qc + q2 + qt + qg) / 5.0f;
    const uint32_t e = good_frame ? d->families : 0U;
    const bool pm = (e & EVIDENCE_PM) && qp > 0.0f;
    const bool carbon = (e & EVIDENCE_CARBON) && (qc > 0.0f || q2 > 0.0f);
    const bool heat = (e & EVIDENCE_HEAT) && qt > 0.0f;
    const bool gas = (e & EVIDENCE_REACTIVE) && qg > 0.0f;
    a->bench_no_data = coverage <= 0.0f;
    /* With no evidence, interpolate from an uninformative six-way prior
     * to a quiet-state preference as usable coverage increases. These
     * bench constants are not fit to labeled sensor recordings. */
    float fire = (5.0f/6.0f)*(1.0f-coverage) + 0.05f*coverage;
    if (pm) fire = (carbon || heat || gas) ? 0.96f : 0.88f;
    else if (carbon || heat || gas)
        fire = ((unsigned)carbon + (unsigned)heat + (unsigned)gas >= 2U) ? 0.88f : 0.65f;
    if (good_frame && (d->reasons & (HINT_DUST | HINT_HUMIDITY)))
        fire = fminf(fire, 0.70f);
    /* Class-neutral fallback. Only A/B ratio affinities are data-derived.
     * B and K share a liquid-like hypothesis; no verified C/D discriminator.
     * Equal prior weights deliberately remain when no ratio is usable. */
    float w[CLASS_COUNT] = {1,1,1,1,1};
    const bool ratio_supported = a->ratio_available && a->assessable_mask == 3U;
    if ((pm || carbon || heat || gas) && ratio_supported)
    {
        float total = a->score[0] + a->score[1];
        if (total > 0.0f)
        {
            const float strength = fminf(1.0f,total/100.0f);
            w[0] += 6.0f * strength * a->score[0]/total;
            w[1] += 3.0f * strength * a->score[1]/total;
            w[4] = w[1]; /* B/K ambiguity, not K-specific evidence */
        }
    }
    /* Secondary, weak hypotheses. Fine particle-rich combustion supports
     * A-like smoke, but does not prove solid fuel. Carbon+heat with measured
     * quiet PM supports a low-soot B/K-like pattern. Never use missing PM
     * as evidence of low soot. Saturation is qualitative only. */
    FeatureValue fine = f->particles.pm25_fraction;
    const bool fine_support = pm && (carbon || gas || heat) && available(fine) &&
        fine.value >= BENCH_PM_FRACTION_MIN && fine.value <= 1.0f &&
        available(f->channel[CH_PM25].raw);
    if (fine_support)
        w[0] += BENCH_FINE_PM_WEIGHT * qp * (fine.degraded ? 0.5f : 1.0f);
    const bool low_pm_support = !pm && carbon && heat && available(f->channel[CH_PM25].raw) &&
        f->channel[CH_PM25].raw.value <= START_PM25_MAX;
    if (low_pm_support)
    {
        w[1] += BENCH_LOW_PM_WEIGHT * qp;
        w[4] += BENCH_LOW_PM_WEIGHT * qp;
    }
    uint32_t profile_signature = 0U;
#if PHOENIX_BENCH_PROFILES
    if (good_frame && !(d->reasons & (HINT_DUST | HINT_HUMIDITY)))
        profile_signature = profile_rank(w,f,pm,carbon,heat,gas);
#endif
    float sum = 0.0f;
    for (unsigned i=0; i<CLASS_COUNT; ++i) sum += w[i];
    a->no_fire_score = 100.0f*(1.0f-fire);
    a->no_fire_assessable = true;
    a->assessable_mask = (1U<<CLASS_COUNT)-1U;
    for (unsigned i=0; i<CLASS_COUNT; ++i) a->score[i] = 100.0f*fire*w[i]/sum;
    /* Smooth only consecutive frames with the same evidence/quality pattern.
     * On a gap, sensor loss, new evidence or ratio availability change, use
     * the current scores immediately. GPIO is always the displayed argmax. */
    const uint32_t signature = e | (quality_code(qp)<<4U) |
        (quality_code(qc)<<7U) | (quality_code(q2)<<10U) |
        (quality_code(qt)<<13U) | (quality_code(qg)<<16U) |
        ((uint32_t)a->ratio_available<<19U) |
        ((uint32_t)((d->reasons & (HINT_DUST | HINT_HUMIDITY)) != 0U)<<20U) |
        ((uint32_t)fine_support<<21U) | ((uint32_t)low_pm_support<<22U) |
        ((uint32_t)ratio_supported<<23U) | (profile_signature<<24U);
    if (good_frame && a->bench_history && signature == a->bench_signature &&
        elapsed_ms(f->frame_ms,a->bench_last_ms) >= HISTORY_PERIOD_MS &&
        elapsed_ms(f->frame_ms,a->bench_last_ms) < 2U*HISTORY_PERIOD_MS)
    {
        a->no_fire_score = BENCH_SCORE_ALPHA*a->no_fire_score +
            (1.0f-BENCH_SCORE_ALPHA)*a->bench_previous_n;
        for (unsigned i=0;i<CLASS_COUNT;++i)
            a->score[i] = BENCH_SCORE_ALPHA*a->score[i] +
                (1.0f-BENCH_SCORE_ALPHA)*a->bench_previous[i];
    }
    a->bench_history = good_frame;
    a->bench_signature = signature;
    a->bench_last_ms = f->frame_ms;
    a->bench_previous_n = a->no_fire_score;
    for (unsigned i=0;i<CLASS_COUNT;++i) a->bench_previous[i] = a->score[i];
    /* Stable tie priority N,A,B,C,D,K. No evidence is not a safe-air
     * determination; no-data and ties are explicitly shown on the LCD. */
    a->leading = PHOENIX_CLEAR;
    float best = a->no_fire_score;
    a->bench_tie = false;
    for (unsigned i=0; i<CLASS_COUNT; ++i)
    {
        if (a->score[i] > best + 0.0001f)
        { best = a->score[i]; a->leading = (PhoenixOutput)(PHOENIX_CLASS_A+i); a->bench_tie = false; }
        else if (fabsf(a->score[i]-best) <= 0.0001f) a->bench_tie = true;
    }
    a->published = a->leading;
}
#endif

void field_advisory_step(FieldAdvisory *a, const PhoenixMonitor *m,
                         const FieldStartup *startup, bool frame_ok, bool preparing)
{
    field_advisory_evidence_step(a,m,startup,frame_ok,preparing);
#if PHOENIX_BENCH_RANKING
    bench_rank(a,m,frame_ok);
#endif
}

PhoenixOutput field_advisory_output(const FieldAdvisory *a, const FieldStartup *startup,
    DetectorState state, bool preparing, bool qualifying, bool frame_ok)
{
#if PHOENIX_BENCH_RANKING
    (void)startup; (void)state; (void)qualifying;
    /* No usable data is not a clear-air result. Keep normal bench argmax
     * reporting with any usable evidence; a critical fault or gap is unavailable. */
    if (!frame_ok || a->bench_no_data)
        return preparing ? PHOENIX_WARMUP : PHOENIX_INACTIVE;
    return a->published >= PHOENIX_CLEAR && a->published <= PHOENIX_CLASS_K
        ? a->published : PHOENIX_INACTIVE;
#else
    if (frame_ok && a->published == PHOENIX_CLASS_A &&
        (state == DETECTOR_SUSPECT || state == DETECTOR_FIRE_EVIDENCE)) return a->published;
    return field_output(startup, state, preparing, qualifying, frame_ok);
#endif
}

void field_trace_append(PhoenixTrace *trace, const SensorSnapshot *raw,
    const SensorSample gas_index[2], const PhoenixMonitor *m,
    const FieldAdvisory *a, PhoenixOutput output, uint32_t now, bool frame_ok)
{
    PhoenixTraceFrame *t = &trace->frames[trace->head];
    *t = (PhoenixTraceFrame){0};
    t->raw = *raw;
    t->gas_index[0] = gas_index[0]; t->gas_index[1] = gas_index[1];
    t->frame_ms = now; t->frame_ok = frame_ok;
    if (frame_ok) {
        t->reasons = m->detector.decision.reasons;
        t->families = m->detector.decision.families;
        t->state = m->detector.decision.state;
        t->valid_mask = m->features.valid_mask;
        t->degraded_mask = m->features.degraded_mask;
    } else t->state = DETECTOR_FAULT;
    for (unsigned i=0;i<CLASS_COUNT;++i) t->score[i] = a->score[i];
    t->no_fire_score = a->no_fire_score; t->output = output;
    t->assessable_mask = a->assessable_mask; t->no_fire_assessable = a->no_fire_assessable;
    t->ratio_available = a->ratio_available; t->observed_ratio = a->observed_ratio;
    t->tie = a->bench_tie; t->no_data = a->bench_no_data;
    trace->head = (trace->head+1U)%PHOENIX_TRACE_DEPTH;
    if (trace->count < PHOENIX_TRACE_DEPTH) ++trace->count;
    ++trace->total;
}
