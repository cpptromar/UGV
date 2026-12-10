# Historical README (superseded by v1.0.0 README)

The material below describes older revisions. Do not use it as the current build configuration.

# Phoenix UGV — Stabilized live bench build

Default build is the actual sensor-driven classifier, not a GPIO demo or scripted sequence. ResponseProfiles weights, sensor drivers, 9 ppm nominal CO, 60 s application preparation cap, smoothing and raw capture are unchanged. Normal usable frames publish the six-state ranking winner. A missing/failed frame or zero usable coverage now produces 001 during preparation or 000 afterward; it is never falsely reported as clear. PB0/PB1/PB2 are push-pull; codes N=010, A=011, B=100, C=101, D=110, K=111. GPIO `Gxxx` on the LCD is the commanded code. The separate GPIOB IDR readback is exposed as `phoenix_gpio_observed`; `phoenix_gpio_commanded` and `phoenix_gpio_mismatch_count` are debugger-visible. A readback mismatch shows GPIO ERR on the status page. Readback is diagnostic only, not a safety interlock or verification of the receiver wiring.

**Disconnected bench mode (`PHOENIX_BENCH_RANKING=1`):** rank outputs can be wrong, tied or uncalibrated, including C/D/K. No suppression controller may act on them. Only attach a high-impedance, read-only measurement instrument/receiver with all actuation physically inhibited. For external operational integration, set `PHOENIX_BENCH_RANKING=0` and rebuild; that guarded path can intentionally return 000 and does not establish safe air or authorize suppression. Static GPIO cannot establish freshness. Validate receiver behavior, electrical levels and the complete independent safety policy before any actuator connection. Use approved facility testing or recorded replay, not improvised fuel fires. See `Tests/GPIO_ACCEPTANCE.md`.

Full source CubeIDE project; clean/build locally to generate Debug/ELF. Host regression and HAL-facing host syntax passed in both modes. No ARM compiler/physical verification or Git push performed. Older revision notes below are historical; this section supersedes earlier descriptions of no-data GPIO and readback.

---

# Phoenix UGV — Integration revision

Default disconnected bench behavior is preserved. No GPIO remapping, new class weights or sensor thresholds in this revision. Added optional PHX1 diagnostic telemetry, a reference receiver, host protocol tests, labeled-trial evaluation and a validation plan. See `Receiver/README.md` and `Tests/VALIDATION_PLAN.md`. Optional USART3 remains off by default; guarded configuration is required before external receiver integration. `sh Tests/run_host_checks.sh` runs the firmware, protocol and evaluator tests with a C compiler and Python 3. No ARM build, physical receiver test or real accuracy measurement yet. The GitHub Actions workflow is supplied for the repository root; move it to the root if the CubeIDE project is nested. No remote push performed.

---

# Phoenix UGV — MultiFeature bench revision

**Disconnected bench build only.** Existing GPIO mapping and continuous six-state argmax are preserved. Set `PHOENIX_BENCH_RANKING=0` before connecting an external receiver; even that guarded mode is not a validated suppression or life-safety controller.

## Current revision: response profiles (disconnected bench only)

This revision is based on Raw Capture. In `classifier_config.h`, `PHOENIX_BENCH_RANKING=1` and `PHOENIX_BENCH_PROFILES=1` enable normalized six-state ranking and provisional response envelopes. Both are for a disconnected bench, not operational suppression. Set `PHOENIX_BENCH_PROFILES=0` to reproduce the previous bench-ranking model; set `PHOENIX_BENCH_RANKING=0` before any external controller integration. The guarded path is unchanged and still needs independent validation. The older descriptions below describe the guarded evidence path, not the enabled bench mode. `PHOENIX_TELEMETRY_ENABLED=1` retains the optional RAW1 logging from the previous capture build; no receiver is necessary. See `Research/RESPONSE_PROFILES.md` and `Receiver/RAW_CAPTURE_README.md`.


## New in this revision
- Low-particulate detector path: carbon plus heat, sustained 5 s with fresh supporting measurements. PM no longer mandatory for monitoring health; qualified clear criteria unchanged. VOC-only and CO2-only remain suspect, not confirmed. Confirmation is evidence, not proof of fire.
- Bench ranking: retain the 33 published A/B gas ratios. Add small provisional A weight for measured fine-rich PM (PM2.5/PM10 >= 0.65) plus a corroborating family; add shared B/K weight for carbon+heat with usable measured PM2.5 <= 15 ug/m3 and no PM evidence. Missing PM is not low PM. These new weights are heuristic, not trained or validated against published soot yields. C/D remain neutral; B/K remain tied. Tied scores still use the previous deterministic GPIO priority. The ranking operates even when gas ratio is missing.
- Smooth consecutive normalized scores at alpha=0.5 only while evidence and quality signature match. Reset on gap, signature change or invalid frame. The GPIO is the argmax of displayed scores, not a separately latched code.
- Debugger trace: pause the disconnected board in CubeIDE Debug and add `phoenix_trace` to Expressions. `head` is the next write index, `count` is retained frames (max 16), `total` is total writes since boot. Oldest index `(head + 16 - count) % 16`. Each frame contains original 18 raw samples with quality, epoch and time, two gas-index samples, masks, flags, scores, detector state and GPIO. RAM only; lost on reset; about 6 KB; no serial dependency. Use a debugger to inspect/copy before resuming. It is not a persistent logger or automatic CSV exporter.
- `Research/` includes the unchanged supplied 131-row CSV, reproducible audit and output. 30 soot/CO2 yield ratios (21 A, 8 B, 1 K) overlap and cannot be directly applied to SPS30 ambient PM readings. Three reported PM/VOC peaks relate to waste vinyl, not transferable to a gas index. Do not invent C/D/K discriminators. External context and matched labeled Phoenix measurements still needed.
- Run `sh Tests/run_host_checks.sh` with a host C compiler; see `Tests/BENCH_TEST_RESULTS.txt`. Build the full CubeIDE project locally and inspect target RAM/flash map. No target ELF or physical accuracy validation included.

---
## Previous BenchRanking notes (superseded where specified above)

**BENCH ONLY: keep PB0/PB1/PB2 disconnected from every external control or suppression receiver.** This package enables `PHOENIX_BENCH_RANKING=1` in `Core/Inc/classifier_config.h`. Set it to 0 and rebuild before external integration; the previous guarded advisory behavior is retained, but is not a validated suppression controller. Do not use any score or GPIO code to establish safe air or select extinguishing media.

The bench ranking layer runs after the existing detector and ratio evidence calculation, including when ratio evidence is missing. All six scores are numeric, normalized to 100 before LCD rounding. Missing class-specific evidence receives equal prior weights; the existing 24 A and 9 B literature yield ratios remain the only empirical class discriminator. B/K share a liquid-like weight, C/D remain prior-only. These are uncalibrated test weights, not probabilities. PM alone gives fire weight 0.88, PM plus carbon/heat/reactive gas 0.96, other single evidence 0.65, multiple non-PM families 0.88, dust/humidity caps at 0.70. Quiet weights interpolate from an uninformative prior to 95% no-fire weight according to available quality. Quality weight V=1, D=0.8, O=0.75; missing/stale/fault=0. These constants are provisional choices, not fitted measurements. Ratio affinity adds bounded A and shared B/K weights discounted by existing quality factors.

After an application frame, PB0/PB1/PB2 carry the argmax: N=010, A=011, B=100, C=101, D=110, K=111. Tie order N,A,B,C,D,K. In the no-data case, all six weights are 16.67% and N is a deterministic tie-break only; LCD shows NO DATA. PM+reactive without ratio gives N=4%, each fire class=19.2%, A wins the tie (not material identification). C/D/K output mapping is implemented and software-tested but those classes cannot be uniquely identified by current evidence. 001 during initial application startup; 000 remains possible during reset, fatal errors or before GPIO initialization. This is not an operational receiver protocol. Three GPIO bits convey only the winner, not six percentages.

LCD top `B:VVVOD A G011` means bench mode, sensor status in TGNPC order, winning state and real GPIO. Bottom rotates all six numeric weights and raw diagnostics. `T` next to winner indicates a tie, `?` indicates a non-confirmed hypothesis. No data is explicit. Integer rounding may make displayed totals differ from 100. Existing sensor conditioning, commissioning (9 ppm inclusive), absolute warnings and detector flags remain unchanged. Use non-combustion diagnostic replay or appropriately controlled lab tests, not indoor smoke exposure.

Host regression: `sh Tests/run_host_checks.sh` runs original guarded behavior, 32 availability combinations and integrated no-ratio smoke replay, including degraded CO, PM saturation and quiet recovery. Host C tests and HAL-facing syntax checks passed; no ARM target compiler or physical board verification in this revision. Build in CubeIDE; Debug/ELF are generated locally.

---

## Previous revision notes (guarded mode, not the enabled bench behavior)

# Phoenix UGV firmware

STM32G474 firmware for the Phoenix urban firefighting senior design project. The board reads five I2C sensors, tracks changes from a clean-air reference, detects combustion evidence and sends advisory results on PB0-PB2. The receiver must independently verify fuel/electrical status and authorize suppression; the GPIO is not an actuator command.

## Code structure

- `sensor_manager.c`: SHT40, SGP41, SCD41, SPS30 and SEN0466 acquisition, retries and quality flags.
- `gas_index.c`: VOC/NOx index calculation using Sensirion algorithm equations.
- `sensor_filter.c`, `sensor_history.c`, `phoenix_pipeline.c`: filtering, sample timestamps and history.
- `baseline_manager.c`, `field_storage.c`: clean-air reference and storage.
- `feature_engine.c`, `fire_detector.c`: baseline changes, slopes, particle and gas evidence.
- `fire_classifier.c`: classification with independent source context.
- `field_policy.c`: early event reports, literature-based A/B pattern scoring and advisory GPIO policy.
- `phoenix_app.c`: application loop and rotating LCD score/status pages.

## Operation

The application leaves startup preparation after at most 60 s. SCD41 is qualified after 60 s of acquisition. The CO channel is provisional (D) after its first 60 s and does not become valid until 300 s; DFRobot recommends more than five minutes for initial power-up and longer after storage. Actual sensor preparation and first clean-air reference collection may take longer. Detection operates on available evidence during preparation. A clear output still needs a qualified reference and valid required measurements. Start in independently verified clean air. Do not commission in smoke. The 9 ppm CO commissioning screen is not a safe-air limit.

Smoke and gas concurrence now enters corroborated combustion evidence after 5 s even without carbon or heat corroboration. Fresh saturated PM is qualitative evidence, not a valid concentration. A 9 ppm nominal CO offset is used as a provisional comparison, with 11 ppm (9+2) contributing carbon evidence even while CO is degraded. Raw CO absolute warnings remain. A valid 9 ppm reading already passes the inclusive commissioning screen; full qualification still waits for physical CO conditioning. If an older stored reference has shifted, recommission only in independently verified clean air, not during smoke. A short-lived provisional quiet CO2 observation is retained before evidence begins, but never stored as a qualified baseline.

The A/B support indices continue using 24 A and 9 B literature mass-yield ratios converted to molar equivalents, source-balanced and discounted for quality, early response and provisional references. The no-fire index uses explicit provisional heuristic evidence weights (PM 55, carbon 25, heat 25, reactive 20). These are independent support indices, not calibrated probabilities, and need not sum to 100. A qualified clear state gives N=100 (no evidence detected, not safety assurance). Unqualified quiet air gives N unavailable. A/B are unavailable without usable ratio evidence. C, D and K remain unavailable without material/electrical context or suitable discriminating measurements. A B-like score does not resolve B/K.

There is no longer a fixed 50-point threshold, 10-point lead, or 20-second ratio age/3-second persistence gate for A-like advisory. Current A-like support must lead B and N, be within the observed A range and outside the observed B range, with particle and carbon/heat/reactive corroboration and no dust/humidity hint. Faults, missing required gases or ambiguous results withdraw the class code. This deliberately does not force a guessed class when data are insufficient. No suppression control is enabled.

LCD top line always shows `TGNPC:VVVVV G010`. W warming, V valid, D degraded, O overrange, F fault, S stale, - missing. Bottom line rotates status and flags, N/A, B/C, D/K. Percent signs represent support on a 0–100 scale, not probabilities. `--` means unassessable, not zero. Score-page prefix S means particle evidence, F corroborated combustion evidence with PM, N qualified clear, ? other/unqualified. `A~` is an untransmitted hint; `A?` is an A-like advisory. `B/K?` is unresolved.

GPIO (PB0, PB1, PB2): 000 unavailable/uncertain (includes unresolved smoke), 001 preparing, 010 qualified clear, 011 A-like advisory, 100 B, 101 C, 110 D, 111 K reserved for independently resolved results. Three static bits cannot carry six percentage values. Receiving system must not treat these bits as suppression authorization. 

Host tests: `sh Tests/run_host_checks.sh` (requires a C compiler). Host replay is synthetic and does not measure field accuracy or physical response time.

## Build

Import the whole folder as an existing STM32CubeIDE project, clean and build. Flash the ELF with ST-LINK. Keep suppression disconnected during verification. If the IDE page erase fails again, use STM32CubeProgrammer full chip erase followed by skip-erase programming of the new ELF; a full erase deletes the stored baseline. Host checks are not target compilation or fire-performance validation.

### Smoke diagnostics revision
The Continuous classifier has a gas-ratio prerequisite even without a minimum score. To diagnose missing class scores, the LCD alternates status/flags with six score fields and live PM2.5 (ug/m3), CO and CO2 (ppm), VOC and NOx indices and ratio availability. S = particulate suspicion, F = corroborated combustion, ? = other/unqualified state on diagnostic pages. OVR = fresh sensor overrange, -- = unavailable. Ratio reason strings distinguish missing gas/reference, low CO2/CO rise, timing and outside-data conditions. A stored reference delta can be used when available in the feature engine; no new arbitrary material scores are added. The GPIO protocol remains unchanged; 000 includes unknown combustion class, not clear. No automatic suppression authorization.
