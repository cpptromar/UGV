#include "baseline_config.h"
/* Baseline guardrails, not fire thresholds.
 * Columns: noise floor, allowed clean window span, maximum cumulative
 * displacement from commissioning, adaptation time constant (seconds). */
const BaselineChannelConfig baseline_channel_config[CH_COUNT] =
{
    [CH_SHT_TEMP_C] = {0.1f, 1.0f, 5.0f, 600.0f},
    [CH_SHT_RH_PCT] = {0.5f, 5.0f, 15.0f, 600.0f},
    [CH_VOC_RAW] = {30.0f, 500.0f, 1500.0f, 1800.0f},
    [CH_NOX_RAW] = {30.0f, 500.0f, 1500.0f, 1800.0f},
    [CH_CO2_PPM] = {10.0f, 100.0f, 300.0f, 1200.0f},
    [CH_SCD_TEMP_C] = {0.1f, 1.0f, 5.0f, 600.0f},
    [CH_SCD_RH_PCT] = {0.5f, 5.0f, 15.0f, 600.0f},
    [CH_PM1] = {0.5f, 5.0f, 10.0f, 1800.0f},
    [CH_PM25] = {0.5f, 5.0f, 10.0f, 1800.0f},
    [CH_PM4] = {0.5f, 5.0f, 10.0f, 1800.0f},
    [CH_PM10] = {0.5f, 5.0f, 10.0f, 1800.0f},
    [CH_NC05] = {1.0f, 20.0f, 50.0f, 1800.0f},
    [CH_NC1] = {1.0f, 20.0f, 50.0f, 1800.0f},
    [CH_NC25] = {1.0f, 20.0f, 50.0f, 1800.0f},
    [CH_NC4] = {1.0f, 20.0f, 50.0f, 1800.0f},
    [CH_NC10] = {1.0f, 20.0f, 50.0f, 1800.0f},
    [CH_PARTICLE_SIZE_UM] = {0.05f, 0.3f, 0.5f, 1800.0f},
    [CH_CO_PPM] = {0.1f, 1.0f, 2.0f, 1800.0f}
};
