#ifndef FEATURE_ENGINE_H
#define FEATURE_ENGINE_H

#include "baseline_manager.h"
#include "phoenix_pipeline.h"

#define FEATURE_VERSION 1U
#define FEATURE_WINDOWS 4U
#define FEATURE_REFERENCES 4U

typedef enum
{
    REF_COMMISSIONING, REF_STORED, REF_ADAPTIVE, REF_EVENT
} FeatureReference;

/* Invalid is not zero evidence. Degraded readings are used only where
 * the detector quality policy permits them. */
typedef struct
{
    float value;
    bool valid;
    bool degraded;
} FeatureValue;

typedef struct
{
    FeatureValue raw_delta;
    FeatureValue filtered_delta;
    FeatureValue raw_z;
} ReferenceFeatures;

typedef struct
{
    FeatureValue mean;
    FeatureValue minimum;
    FeatureValue maximum;
    FeatureValue slope_per_s;
    uint32_t span_ms;
    uint16_t samples;
    bool sufficient_coverage;
} TrendFeatures;

typedef struct
{
    FeatureValue raw;
    FeatureValue filtered;
    SampleQuality quality;
    uint32_t age_ms;
    bool fresh;
    ReferenceFeatures reference[FEATURE_REFERENCES];
    TrendFeatures trend[FEATURE_WINDOWS];
} ChannelFeatures;

typedef struct
{
    FeatureValue mass_band[4];    /* 0.3–1, 1–2.5, 2.5–4, 4–10 um; ug/m3 */
    FeatureValue number_band[5];  /* 0.3–0.5, 0.5–1, 1–2.5, 2.5–4, 4–10 um; #/cm3 */
    FeatureValue pm1_fraction;
    FeatureValue pm25_fraction;
    FeatureValue pm4_fraction;
    FeatureValue nc05_fraction;
} ParticleFeatures;

typedef struct
{
    FeatureValue positive_exposure; /* raw channel units * seconds */
    FeatureValue peak_delta;
    uint32_t observed_ms;
    uint32_t first_above_ms; /* elapsed since observation start, not ignition */
    uint32_t above_ms;       /* observed duration, conservative interval count */
    bool crossed;
    bool above_on_first_sample;
    bool complete;         /* no lost interval after observation started */
} EventChannelFeatures;

typedef struct
{
    EventChannelFeatures channel[CH_COUNT];
    BaselineReference reference;
    uint32_t start_ms;
    uint32_t last_frame_ms;
    uint32_t last_sample_ms[CH_COUNT];
    uint32_t epoch[CH_COUNT];
    float last_delta[CH_COUNT];
    uint32_t seen_mask;
    bool active;
    bool started;
    bool onset_unknown;
} FeatureEvent;

typedef struct
{
    uint32_t frame_ms;
    uint32_t valid_mask;
    uint32_t degraded_mask;
    uint32_t fresh_mask;
    ChannelFeatures channel[CH_COUNT];
    ParticleFeatures particles;
    FeatureValue sht_absolute_humidity_g_m3;
    FeatureValue scd_absolute_humidity_g_m3;
    FeatureValue temperature_difference_c;
    FeatureValue co_co2_observed_ratio;
    bool gas_ratio_mature; /* lag guard, not proof of equilibrium or class */
} FireFeatures;

/* Calculate from the current accepted pipeline frame and its raw snapshot,
 * BEFORE changing any baseline. Does not grant classification permission. */
bool feature_extract(const PhoenixPipeline *pipeline, const SensorSnapshot *raw,
                     const BaselineManager *baseline, const FeatureEvent *event,
                     FireFeatures *out);
void feature_event_begin(FeatureEvent *event, const BaselineReference *reference,
                         uint32_t now_ms, bool onset_unknown);
/* Call on each accepted processing frame after beginning an event. */
bool feature_event_update(FeatureEvent *event, const FireFeatures *features,
                          const SensorSnapshot *raw);
void feature_event_end(FeatureEvent *event);

#endif
