#include "phoenix_config.h"

/* Initial software settings, not calibrated fire thresholds. */
const ChannelConfig phoenix_channel_config[CH_COUNT] =
{
    [CH_SHT_TEMP_C] = {3000U, 2.0f},
    [CH_SHT_RH_PCT] = {3000U, 2.0f},
    [CH_VOC_RAW] = {3000U, 1.0f},
    [CH_NOX_RAW] = {3000U, 1.0f},
    [CH_CO2_PPM] = {12000U, 5.0f},
    [CH_SCD_TEMP_C] = {12000U, 5.0f},
    [CH_SCD_RH_PCT] = {12000U, 5.0f},
    [CH_PM1] = {3000U, 1.0f},
    [CH_PM25] = {3000U, 1.0f},
    [CH_PM4] = {3000U, 1.0f},
    [CH_PM10] = {3000U, 1.0f},
    [CH_NC05] = {3000U, 1.0f},
    [CH_NC1] = {3000U, 1.0f},
    [CH_NC25] = {3000U, 1.0f},
    [CH_NC4] = {3000U, 1.0f},
    [CH_NC10] = {3000U, 1.0f},
    [CH_PARTICLE_SIZE_UM] = {3000U, 1.0f},
    [CH_CO_PPM] = {5000U, 2.0f}
};

const uint32_t phoenix_windows_ms[4] = {5000U, 20000U, 60000U, 120000U};
