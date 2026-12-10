#include "phoenix_monitor.h"
#include "baseline_config.h"
#include <string.h>

void phoenix_monitor_init(PhoenixMonitor *m, uint32_t sensor_identity)
{
    if (m == NULL) { return; }
    memset(m, 0, sizeof(*m));
    baseline_init(&m->baseline, sensor_identity);
    fire_detector_init(&m->detector);
}

bool phoenix_monitor_step(PhoenixMonitor *m, const PhoenixPipeline *p,
                          const SensorSnapshot *raw, DetectorInputs inputs)
{
    if (m == NULL || p == NULL || raw == NULL || !p->started) { return false; }
    if (m->detector.started)
    {
        const uint32_t dt = elapsed_ms(p->last_frame_ms, m->detector.last_ms);
        if (dt < HISTORY_PERIOD_MS || dt >= UINT32_C(0x80000000)) { return false; }
        if (p->history.count == 1U) { inputs.critical_fault = true; }
    }
    if (!feature_extract(p, raw, &m->baseline, &m->event, &m->features)) { return false; }
    /* Track per-channel continuity; a local restart is not a global bus fault. */
    for (unsigned i = 0U; i < CH_COUNT; ++i)
    {
        const uint32_t bit = UINT32_C(1) << i;
        if ((m->features.valid_mask & bit) == 0U) { continue; }
        /* A device restart invalidates its reference continuity, not the
         * entire detector. Baseline and event managers check channel epochs. */
        m->epoch[i] = raw->channel[i].epoch;
        m->seen_mask |= bit;
    }
    inputs.reference_return = inputs.reference_return && m->had_clear &&
        baseline_matches_reference(&m->baseline, raw, p->last_frame_ms);
    if (!fire_detector_step(&m->detector, &m->features, &m->baseline, inputs)) { return false; }
    DetectorDecision *d = &m->detector.decision;
    /* Do not mutate the reference until the detector has evaluated the old one. */
    if (!baseline_step(&m->baseline, raw, p->fresh_mask, p->last_frame_ms, d->permission))
    { return false; }
    /* The baseline manager has its own drift/epoch/coverage guards. If it
     * revokes permission, never publish a conflicting clear decision. */
    if (d->state == DETECTOR_CLEAR && !m->baseline.local_qualified)
    {
        d->state = DETECTOR_RECOVERY;
        d->permission = BASELINE_UNKNOWN;
        d->event_active = true;
        d->reasons |= REASON_BASELINE_GUARD;
    }
    if (d->event_active && !m->event.active)
    {
        feature_event_begin(&m->event, &m->baseline.event, p->last_frame_ms, !m->had_clear || d->state == DETECTOR_FAULT);
    }
    if (m->event.active && !d->event_active) { feature_event_end(&m->event); }
    if (m->event.active && !feature_event_update(&m->event, &m->features, raw)) { return false; }
    if (d->state == DETECTOR_CLEAR) { m->had_clear = true; }
    return true;
}
