# Provisional response profiles — 2026-12-09

The user reported that the previously discussed broad response ranges agreed with their observations. No numerical board readings, event labels, times or raw logs were supplied in that message. This is qualitative feedback, not calibration or held-out validation. The original 131-record CSV and published A/B gas-ratio model are unchanged.

The following are the provisional positive baseline-relative bands used by the bench ranking layer (not published ambient concentrations):

| Class | CO ppm | CO2 ppm | PM2.5 ug/m3 | Temperature C |
|---|---:|---:|---:|---:|
| A | 5–150 | 100–1500 | 100–1000 | 1–15 |
| B | 0–10 | 100–2000 | 0–200 | 1–20 |
| C | unspecified | unspecified | unspecified | unspecified |
| D | 0–5 | 0–100 | 10–1000 | unspecified |
| K | 0–100 | 50–1500 | 100–1000 | 1–15 |

The bounds are fuzzy envelopes, not detection thresholds or exposure limits. The no-fire ranking remains the previous evidence/coverage model. VOC/NOx remain nonspecific detection evidence, not class-specific concentration bands. D support is conditional on particles + heat and measured low carbon-gas increases. C receives no new chemical weight: energized electrical status is independent context. K and A/B overlap; no independently demonstrated K discriminator.

Implementation: `field_policy.c` `profile_rank` uses >=2 evidence families, no dust/humidity hint, and >=3 usable numeric deltas including PM2.5 from a single reference (event, commissioning or stored, in that order). A missing/overrange PM value disables this numerical layer, but the previous detector/bench ranking continues. SHT temperature is preferred; SCD temperature is fallback. For each available dimension, support is 1/(1+distance/width), with distance outside its band and width=max(floor, half band span). Floors: 2 ppm CO, 50 ppm CO2, 10 ug/m3 PM, 1 C. Negative deltas are clipped to zero only for this envelope. Degraded delta weight 0.5, valid 1. Class bonus is 1.5*(quality_sum/4)*max(0,2*weighted_average_support-1). This bonus is bounded, not fitted. Normalized six-state output, tie order, GPIO argmax, nominal 9 ppm CO, and sensor timing unchanged. Smoothing signature now also includes profile reference and availability mask. No source-specific suppression control.

The first integrated regression exposed an unwanted low-soot ranking when PM was saturated; the valid PM requirement corrected it. The host runner now exercises the enabled and disabled profiles, synthetic A/B and overlapping profiles, removal of numerical support with missing PM reference or saturation, and raw CSV/CRC interoperability. The low-carbon thermal aerosol test favors K narrowly over B/A and D; this is a known ambiguity, not a successful identification. D/C do not have reliable distinguishing evidence. See `Tests/BENCH_TEST_RESULTS.txt` for actual synthetic outputs. No ARM toolchain available; no physical verification or accuracy estimates for this revision. Do not connect suppression in bench mode.
