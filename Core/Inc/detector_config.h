#ifndef DETECTOR_CONFIG_H
#define DETECTOR_CONFIG_H

/* Initial detection parameters.
 * They are not validated fire or safe-air limits. */
#define DETECTOR_CONFIG_VERSION 1U
#define DETECTOR_CONFIRM_MS 5000U
#define DETECTOR_REPORT_MS 3000U
#define DETECTOR_QUIET_MS 60000U
#define DETECTOR_Z_MIN 3.0f
#define DETECTOR_CO_DELTA 2.0f
/* Bench-indicated offset, not proof of clean or safe air. */
#define DETECTOR_CO_NOMINAL 9.0f
#define DETECTOR_CO2_DELTA 50.0f
#define DETECTOR_PM_DELTA 5.0f
#define DETECTOR_TEMP_DELTA 2.0f
#define DETECTOR_VOC_DELTA 500.0f
#define DETECTOR_NOX_DELTA 500.0f
#define DETECTOR_VOC_INDEX 150.0f
#define DETECTOR_NOX_INDEX 10.0f
#define DETECTOR_RH_DELTA 8.0f
#define DETECTOR_CO_ABS 10.0f
#define DETECTOR_PM_ABS 50.0f
#define DETECTOR_TEMP_ABS 50.0f
#define DETECTOR_CO2_ABS 2000.0f
#define DETECTOR_CO_SLOPE 0.2f
#define DETECTOR_PM_SLOPE 2.0f
#define DETECTOR_TEMP_SLOPE 0.1f
#define DETECTOR_CO2_SLOPE 10.0f
#endif
