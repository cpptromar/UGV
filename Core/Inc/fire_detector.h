#ifndef FIRE_DETECTOR_H
#define FIRE_DETECTOR_H

#include "feature_engine.h"

/* Detection and suppression authorization are separate. */
typedef enum
{
    DETECTOR_PREPARING, DETECTOR_CLEAR, DETECTOR_SUSPECT,
    DETECTOR_FIRE_EVIDENCE, DETECTOR_RECOVERY, DETECTOR_UNQUALIFIED,
    DETECTOR_FAULT
} DetectorState;

enum
{
    EVIDENCE_CARBON = 1U, EVIDENCE_PM = 2U, EVIDENCE_HEAT = 4U,
    EVIDENCE_REACTIVE = 8U,
    HINT_DUST = 16U, HINT_HUMIDITY = 32U, HINT_VOC_ONLY = 64U,
    HINT_CO2_ONLY = 128U, HINT_EXHAUST_OR_FIRE = 256U,
    REASON_ABSOLUTE = 512U, REASON_GAP = 1024U,
    REASON_NO_REFERENCE = 2048U, REASON_INSUFFICIENT_HEALTH = 4096U,
    REASON_OVERRANGE = 8192U, REASON_CRITICAL_FAULT = 16384U,
    REASON_BASELINE_GUARD = 32768U
};

typedef struct
{
    DetectorState state;
    BaselinePermission permission;
    uint32_t reasons;
    uint32_t families;
    uint32_t confirming_ms;
    bool event_active;
} DetectorDecision;

typedef struct
{
    DetectorDecision decision;
    uint32_t last_ms;
    uint32_t confirmation_start_ms;
    uint32_t quiet_start_ms;
    uint32_t fresh_confirmation;
    bool started;
    bool confirming;
    bool quiet;
} FireDetector;

/* clean_authorized: independently verified clean air, not a quiet signal.
 * critical_fault: independent hardware/scheduler/bus fault indication. */
typedef struct
{
    bool clean_authorized;
    bool preparing;
    bool critical_fault;
    bool reactive_index; /* Fresh compensated VOC/NOx index alert. */
    bool gas_index_ready; /* Both current index readings are available. */
    bool reference_return; /* Existing clean reference matches; no new learning. */
} DetectorInputs;

void fire_detector_init(FireDetector *d);
bool fire_detector_step(FireDetector *d, const FireFeatures *f,
                        const BaselineManager *baseline, DetectorInputs inputs);

#endif
