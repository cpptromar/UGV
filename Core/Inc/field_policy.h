#ifndef FIELD_POLICY_H
#define FIELD_POLICY_H
#include "fire_classifier.h"
#include "classifier_config.h"

typedef struct
{
    bool locked;
    bool finished;
} FieldStartup;

/* Start in independently checked clean air. These screens can reject a
 * bad startup, but cannot establish that unknown air is safe. */
void field_startup_init(FieldStartup *startup, bool fault_reset);
bool field_startup_permission(FieldStartup *startup, const SensorSnapshot *raw,
                              uint32_t now, bool preparing);
void field_startup_observe(FieldStartup *startup, DetectorState state,
                           uint32_t reasons, bool preparing, bool frame_ok);
PhoenixOutput field_output(const FieldStartup *startup, DetectorState state,
                           bool preparing, bool qualifying, bool frame_ok);
const char *field_pattern(const ClassDecision *c, const DetectorDecision *d);
/* LCD combustion report, separate from the advisory class GPIO. */
typedef enum { REPORT_NONE, REPORT_SMOKE, REPORT_POSSIBLE,
               REPORT_A_HINT, REPORT_BK_HINT, REPORT_FIRE } FieldReportKind;
typedef struct
{
    FieldReportKind kind;
    uint32_t since_ms;
    uint32_t last_ms;
    uint32_t fresh_families;
    bool tracking;
    bool started;
    bool current;
} FieldReport;
void field_report_init(FieldReport *r);
void field_report_step(FieldReport *r, const FireFeatures *f,
                       const DetectorDecision *d, const ClassDecision *c,
                       bool frame_ok, bool preparing, bool reactive_fresh);
const char *field_report_text(const FieldReport *r, const DetectorDecision *d,
                              bool frame_ok, bool startup_locked, bool preparing);
/* Continuous class scores. Bench mode displays normalized hypothesis weights. */
typedef struct
{
    float score[CLASS_COUNT]; /* independent pattern support; unavailable mask bits are not zero probability */
    float no_fire_score;
    bool no_fire_assessable;
    bool provisional_ratio;
    bool ratio_available;
    float observed_ratio;
    const char *ratio_status;
    float quiet_co2;
    uint32_t quiet_co2_ms;
    bool quiet_co2_valid;
    uint32_t assessable_mask;
    PhoenixOutput leading, published;
    bool bench_no_data;
    bool bench_tie;
    float bench_previous[CLASS_COUNT];
    float bench_previous_n;
    uint32_t bench_last_ms;
    uint32_t bench_signature;
    bool bench_history;
} FieldAdvisory;
void field_advisory_init(FieldAdvisory *a);
void field_advisory_step(FieldAdvisory *a, const PhoenixMonitor *m,
                         const FieldStartup *startup, bool frame_ok, bool preparing);
PhoenixOutput field_advisory_output(const FieldAdvisory *a, const FieldStartup *startup,
    DetectorState state, bool preparing, bool qualifying, bool frame_ok);
/* Volatile debugger-readable RAM trace; no UART/USB or flash writes.
 * Frame order: (head + depth - count) % depth, advancing modulo depth. */
typedef struct {
    SensorSnapshot raw;
    SensorSample gas_index[2];
    uint32_t frame_ms, reasons, families, valid_mask, degraded_mask, assessable_mask;
    float score[CLASS_COUNT], no_fire_score, observed_ratio;
    PhoenixOutput output;
    DetectorState state;
    bool frame_ok, ratio_available, tie, no_data, no_fire_assessable;
} PhoenixTraceFrame;
typedef struct {
    PhoenixTraceFrame frames[PHOENIX_TRACE_DEPTH];
    uint32_t head, count, total;
} PhoenixTrace;
void field_trace_append(PhoenixTrace *trace, const SensorSnapshot *raw,
    const SensorSample gas_index[2], const PhoenixMonitor *m,
    const FieldAdvisory *a, PhoenixOutput output, uint32_t now, bool frame_ok);
#endif
