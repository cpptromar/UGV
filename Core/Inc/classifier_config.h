#ifndef CLASSIFIER_CONFIG_H
#define CLASSIFIER_CONFIG_H

/* Initial classification settings; scores are not probabilities. */
#define CLASSIFIER_CONFIG_VERSION 4U
/* DISCONNECTED BENCH ONLY. Never use these forced hypotheses to select
 * suppressant, authorize intervention, or determine safe air. Set to 0
 * before integrating an external receiver. */
#ifndef PHOENIX_BENCH_RANKING
#define PHOENIX_BENCH_RANKING 1
#endif
/* Bench-only feature weights: engineering hypotheses, not fitted probabilities. */
#define BENCH_FINE_PM_WEIGHT 0.5f
#define BENCH_LOW_PM_WEIGHT 1.0f
#define BENCH_PM_FRACTION_MIN 0.65f
#define BENCH_SCORE_ALPHA 0.5f
/* Provisional response envelopes: bench-only, never calibrated likelihoods. */
#ifndef PHOENIX_BENCH_PROFILES
#define PHOENIX_BENCH_PROFILES 1
#endif
#define BENCH_PROFILE_MAX_BONUS 1.5f
#define BENCH_PROFILE_MIN_CHANNELS 3U
#define PHOENIX_TRACE_DEPTH 16U
#define CLASS_CONTEXT_MAX_AGE_MS 5000U
#define CLASS_CONFIRM_MS 5000U
#define CLASS_SCORE_MIN 0.75f
#define CLASS_MARGIN_MIN 0.25f
#define CLASS_DETECTION_WEIGHT 0.20f
#define CLASS_CONTEXT_WEIGHT 0.65f
#define CLASS_PATTERN_WEIGHT 0.15f
/* Observed ppm/ppm ratio boundaries, not literature mass yields. */
#define CLASS_RATIO_LOW 0.01f
#define CLASS_RATIO_HIGH 0.10f
/* Advisory pattern score (0–100), not a calibrated probability. */
/* Mass-yield ratios converted to molar ratios: CO/CO2 * 44.0095/28.0101.
 * A: 24 tests, 4 projects; B: 9 tests, 1 project. Not ambient training data. */
#define ADVISORY_A_MIN 0.003791308f
#define ADVISORY_A_MAX 0.351323709f
#define ADVISORY_B_MAX 0.004430787f
#define ADVISORY_LOG_WIDTH 1.098612289f /* log(3), smoothing choice, not a fitted parameter */
#endif
