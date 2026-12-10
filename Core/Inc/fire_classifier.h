#ifndef FIRE_CLASSIFIER_H
#define FIRE_CLASSIFIER_H
#include "phoenix_monitor.h"

#define CLASS_COUNT 5U

typedef enum
{
    FUEL_UNKNOWN, FUEL_SOLID, FUEL_FLAMMABLE_LIQUID_GAS,
    FUEL_COMBUSTIBLE_METAL, FUEL_COOKING_MEDIA
} FuelContext;

typedef enum { ELECTRICAL_UNKNOWN, ELECTRICAL_NOT_ENERGIZED,
               ELECTRICAL_ENERGIZED } ElectricalContext;

/* Set only by an independent, trusted source. A camera label alone cannot
 * establish energization. Bind observations to the current source/event. */
typedef struct
{
    FuelContext fuel;
    ElectricalContext electrical;
    uint32_t observed_ms;
    uint32_t event_start_ms;
    bool verified;
    bool fire_source_confirmed;
    bool conflicting_sources;
} ClassContext;

enum
{
    CLASS_REASON_NO_DETECTION = 1U, CLASS_REASON_NO_CONTEXT = 2U,
    CLASS_REASON_CONFLICT = 4U, CLASS_REASON_HEALTH = 8U,
    CLASS_REASON_MARGIN = 16U, CLASS_REASON_PERSISTENCE = 32U,
    CLASS_REASON_GAP = 64U, CLASS_REASON_NUISANCE = 128U
};

typedef struct
{
    bool co_dominant;
    bool co2_dominant;
    bool thermal_particle;
    bool gas_ratio_available;
} CombustionPattern;

typedef struct
{
    float score[CLASS_COUNT]; /* A, B, C, D, K; heuristic, not probability */
    uint32_t eligible_mask;
    uint32_t reasons;
    uint32_t persistence_ms;
    CombustionPattern pattern;
    PhoenixOutput advisory_class; /* advisory result only */
} ClassDecision;

typedef struct
{
    ClassDecision decision;
    PhoenixOutput pending;
    uint32_t pending_since_ms;
    uint32_t last_ms;
    uint32_t event_start_ms;
    uint32_t fresh_families;
    bool started;
} FireClassifier;

void fire_classifier_init(FireClassifier *c);
/* Call only after a successful monitor step. A rejected call revokes
 * advisory output. Never use advisory_class directly for GPIO. */
bool fire_classifier_step(FireClassifier *c, const PhoenixMonitor *m,
                          const ClassContext *context);
#endif
