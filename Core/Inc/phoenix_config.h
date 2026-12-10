#ifndef PHOENIX_CONFIG_H
#define PHOENIX_CONFIG_H

#include "phoenix_types.h"

#define PHOENIX_SCHEMA_VERSION 1U
#define PHOENIX_CONFIG_VERSION 1U
#define HISTORY_CAPACITY 121U
#define HISTORY_PERIOD_MS 1000U

typedef struct
{
    uint32_t stale_ms;
    float filter_tau_s;
} ChannelConfig;

extern const ChannelConfig phoenix_channel_config[CH_COUNT];
extern const uint32_t phoenix_windows_ms[4];

#endif
