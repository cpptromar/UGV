#ifndef BASELINE_MANAGER_H
#define BASELINE_MANAGER_H

#include "phoenix_types.h"

#define BASELINE_POINTS 61U
#define BASELINE_RECORD_VERSION 1U
/* Fixed little-endian format, independent of C struct padding. */
#define BASELINE_RECORD_BYTES (32U + 2U * (8U + 12U * CH_COUNT))

typedef enum
{
    BASELINE_BOOT_OBSERVE,
    BASELINE_CLEAN_QUALIFY,
    BASELINE_ADAPT_CLEAR,
    BASELINE_FROZEN_EVENT,
    BASELINE_RECOVERY_HOLD,
    BASELINE_UNQUALIFIED
} BaselineMode;

/* The detector must evaluate the old reference BEFORE granting permission.
 * VERIFIED_CLEAN requires independent clean-air authorization, not just low slopes. */
typedef enum
{
    BASELINE_UNKNOWN = 0,
    BASELINE_VERIFIED_CLEAN,
    BASELINE_MONITOR_CLEAR,
    BASELINE_SUSPECT,
    BASELINE_CRITICAL_FAULT,
    BASELINE_REUSE_REFERENCE
} BaselinePermission;

typedef struct
{
    float center[CH_COUNT];
    float sigma[CH_COUNT];
    uint32_t count[CH_COUNT];
    uint32_t valid_mask;
    uint32_t degraded_mask;
} BaselineReference;

typedef struct
{
    BaselineReference commissioning;
    BaselineReference stored;
    BaselineReference adaptive;
    BaselineReference event;
    BaselineMode mode;
    uint32_t identity; /* caller-provided verified sensor-set identity, nonzero */
    uint32_t sequence;
    bool dirty;
    bool event_latched;
    bool local_qualified;
    bool clock_started;
    bool collecting;
    bool recovery_pending;
    uint32_t last_frame_ms;
    uint32_t start_ms;
    uint32_t epoch[CH_COUNT];
    uint32_t last_sample_ms[CH_COUNT];
    uint32_t first_sample_ms[CH_COUNT];
    uint8_t count[CH_COUNT];
    uint32_t degraded_mask;
    float observations[CH_COUNT][BASELINE_POINTS];
} BaselineManager;

void baseline_init(BaselineManager *m, uint32_t sensor_identity);
/* Check whether the current air matches the original reference. No learning. */
bool baseline_matches_reference(const BaselineManager *m, const SensorSnapshot *raw,
                                uint32_t now);
/* Raw snapshot + genuinely fresh mask from the pipeline. Call at 1 Hz.
 * No detector is implemented here; UNKNOWN is the safe default. */
bool baseline_step(BaselineManager *m, const SensorSnapshot *raw,
                   uint32_t fresh_mask, uint32_t now_ms,
                   BaselinePermission permission);
/* Export only qualified commissioning/stored references. Actual flash writes
 * and sensor identity/age verification are responsibilities of the adapter. */
bool baseline_encode(const BaselineManager *m, uint8_t *record, size_t size);
bool baseline_restore(BaselineManager *m, const uint8_t *record, size_t size,
                      uint32_t expected_identity);
#endif
