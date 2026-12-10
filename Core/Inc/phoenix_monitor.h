#ifndef PHOENIX_MONITOR_H
#define PHOENIX_MONITOR_H
#include "fire_detector.h"

typedef struct
{
    BaselineManager baseline;
    FireFeatures features;
    FeatureEvent event;
    FireDetector detector;
    uint32_t epoch[CH_COUNT];
    uint32_t seen_mask;
    bool had_clear;
} PhoenixMonitor;

void phoenix_monitor_init(PhoenixMonitor *m, uint32_t sensor_identity);
/* Call once per accepted pipeline frame. Authority is a separate input.
 * This module does not drive the output pins. */
bool phoenix_monitor_step(PhoenixMonitor *m, const PhoenixPipeline *p,
                          const SensorSnapshot *raw, DetectorInputs inputs);
#endif
