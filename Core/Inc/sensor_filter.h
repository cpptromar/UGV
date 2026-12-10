#ifndef SENSOR_FILTER_H
#define SENSOR_FILTER_H

#include "phoenix_types.h"

typedef struct
{
    float recent[3];
    uint8_t count;
    uint8_t next;
    bool seen;
    bool initialized;
    SensorSample last;
    SensorSample filtered;
} ChannelFilter;

typedef struct
{
    ChannelFilter channel[CH_COUNT];
} SensorFilter;

void sensor_filter_init(SensorFilter *filter);
/* Returns a mask of channels with genuinely new usable measurements. */
uint32_t sensor_filter_update(SensorFilter *filter,
                              const SensorSnapshot *raw,
                              uint32_t now_ms,
                              SensorSnapshot *out);

#endif
