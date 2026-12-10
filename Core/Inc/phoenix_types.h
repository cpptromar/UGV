#ifndef PHOENIX_TYPES_H
#define PHOENIX_TYPES_H

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

/* Output bit order is PB0, PB1, PB2. */
typedef enum
{
    PHOENIX_INACTIVE = 0,
    PHOENIX_WARMUP = 1,
    PHOENIX_CLEAR = 2,
    PHOENIX_CLASS_A = 3,
    PHOENIX_CLASS_B = 4,
    PHOENIX_CLASS_C = 5,
    PHOENIX_CLASS_D = 6,
    PHOENIX_CLASS_K = 7
} PhoenixOutput;

typedef enum
{
    CH_SHT_TEMP_C, CH_SHT_RH_PCT,
    CH_VOC_RAW, CH_NOX_RAW,
    CH_CO2_PPM, CH_SCD_TEMP_C, CH_SCD_RH_PCT,
    CH_PM1, CH_PM25, CH_PM4, CH_PM10,
    CH_NC05, CH_NC1, CH_NC25, CH_NC4, CH_NC10,
    CH_PARTICLE_SIZE_UM, CH_CO_PPM,
    CH_COUNT
} PhoenixChannel;

typedef enum
{
    SAMPLE_MISSING = 0,
    SAMPLE_WARMING,
    SAMPLE_VALID,
    SAMPLE_DEGRADED,
    SAMPLE_OVERRANGE,
    SAMPLE_FAULT,
    SAMPLE_STALE
} SampleQuality;

/* Timestamp belongs to the actual reading, not the processing loop.
 * Epoch changes when the physical sensor is restarted or replaced. */
typedef struct
{
    float value;
    uint32_t sample_ms;
    uint32_t epoch;
    SampleQuality quality;
} SensorSample;

typedef struct
{
    SensorSample channel[CH_COUNT];
} SensorSnapshot;

static inline bool sample_usable(SampleQuality quality)
{
    return quality == SAMPLE_VALID || quality == SAMPLE_DEGRADED;
}

/* Unsigned subtraction handles the HAL tick wrapping around. */
static inline uint32_t elapsed_ms(uint32_t now_ms, uint32_t then_ms)
{
    return now_ms - then_ms;
}

#endif
