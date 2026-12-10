#include "phoenix_pipeline.h"
#include <string.h>

void phoenix_pipeline_init(PhoenixPipeline *pipeline)
{
    memset(pipeline, 0, sizeof(*pipeline));
    sensor_filter_init(&pipeline->filter);
    sensor_history_init(&pipeline->history);
}

bool phoenix_pipeline_step(PhoenixPipeline *pipeline, const SensorSnapshot *raw,
                           uint32_t now_ms)
{
    if (pipeline == NULL || raw == NULL) { return false; }
    if (pipeline->started)
    {
        const uint32_t dt = elapsed_ms(now_ms, pipeline->last_frame_ms);
        if (dt < HISTORY_PERIOD_MS || dt >= UINT32_C(0x80000000)) { return false; }
        /* Do not estimate continuous history across a missing processing frame. */
        if (dt >= 2U * HISTORY_PERIOD_MS) { phoenix_pipeline_init(pipeline); }
    }
    pipeline->fresh_mask = sensor_filter_update(&pipeline->filter, raw, now_ms,
                                                &pipeline->filtered);
    if (!sensor_history_push(&pipeline->history, &pipeline->filtered,
                             pipeline->fresh_mask, now_ms)) { return false; }
    pipeline->started = true;
    pipeline->last_frame_ms = now_ms;
    return true;
}
