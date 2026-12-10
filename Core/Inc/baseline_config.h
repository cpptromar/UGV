#ifndef BASELINE_CONFIG_H
#define BASELINE_CONFIG_H
#include "phoenix_types.h"
#define BASELINE_CONFIG_VERSION 1U
#define BASELINE_QUALIFY_MS 60000U
#define BASELINE_MIN_SPAN_MS 45000U
#define BASELINE_MAX_FRAME_GAP_MS 2000U
#define BASELINE_MIN_FAST_COUNT 45U
#define BASELINE_MIN_SLOW_COUNT 9U
#define BASELINE_REQUIRED_MASK ((UINT32_C(1)<<CH_CO_PPM) | (UINT32_C(1)<<CH_CO2_PPM) | (UINT32_C(1)<<CH_PM25))
#define BASELINE_TEMP_MASK ((UINT32_C(1)<<CH_SHT_TEMP_C) | (UINT32_C(1)<<CH_SCD_TEMP_C))
typedef struct
{
    float noise_floor;
    float max_clean_span;
    float max_reference_shift;
    float tau_s;
} BaselineChannelConfig;
extern const BaselineChannelConfig baseline_channel_config[CH_COUNT];
#endif
