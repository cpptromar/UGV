#ifndef SENSOR_HISTORY_H
#define SENSOR_HISTORY_H

#include "phoenix_config.h"

typedef struct
{
    uint32_t frame_ms;
    uint32_t fresh_mask;
    SensorSnapshot snapshot;
} HistoryFrame;

typedef struct
{
    HistoryFrame frame[HISTORY_CAPACITY];
    size_t next;
    size_t count;
} SensorHistory;

typedef struct
{
    size_t samples;
    uint32_t span_ms;
    float mean;
    float slope_per_s;
    bool slope_valid;
    bool full_window;
} WindowStats;

void sensor_history_init(SensorHistory *history);
bool sensor_history_push(SensorHistory *history, const SensorSnapshot *snapshot,
                         uint32_t fresh_mask, uint32_t now_ms);
WindowStats sensor_history_stats(const SensorHistory *history, PhoenixChannel ch,
                                 uint32_t now_ms, uint32_t window_ms);

#endif
