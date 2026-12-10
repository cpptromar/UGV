#ifndef PHOENIX_PIPELINE_H
#define PHOENIX_PIPELINE_H

#include "sensor_filter.h"
#include "sensor_history.h"

typedef struct
{
    SensorFilter filter;
    SensorHistory history;
    SensorSnapshot filtered;
    uint32_t fresh_mask;
    uint32_t last_frame_ms;
    bool started;
} PhoenixPipeline;

void phoenix_pipeline_init(PhoenixPipeline *pipeline);
/* Reject early/duplicate/backward frames without changing filter state.
 * Caller provides a snapshot on the 1 Hz processing schedule. */
bool phoenix_pipeline_step(PhoenixPipeline *pipeline, const SensorSnapshot *raw,
                           uint32_t now_ms);

#endif
