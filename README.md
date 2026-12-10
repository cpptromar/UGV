<<<<<<< HEAD
# UGV
=======
# Phoenix UGV — v1.0.0

Senior design prototype firmware for the STM32G474CBT6. Phoenix acquires environmental measurements, detects combustion evidence, ranks six possible states and reports the leading hypothesis on three GPIO pins and a 16×2 LCD.

**Release scope:** live, sensor-driven bench prototype; not a certified fire alarm, air-quality safety instrument or automatic suppression controller. Default bench mode can produce an incorrect or tied class. Connect only a read-only receiver with actuation physically inhibited. For guarded integration, rebuild with `PHOENIX_BENCH_RANKING=0`; this mode intentionally withholds uncertain outputs and still requires independent system validation.

## Build and flash

1. Extract the ZIP and import the `Phoenix_UGV` directory into STM32CubeIDE using Existing Projects into Workspace. Use the included `.project` and `.cproject`; do not regenerate the `.ioc` for this release.
2. Select the Debug configuration, clean and build the project. CubeIDE creates `Debug/Phoenix_UGV.elf`. Generated files are intentionally not distributed or tracked.
3. Connect ST-LINK and program the board using Run. Confirm successful download verification. If programming fails, inspect the connection and flash configuration before changing option bytes.
4. Begin in independently verified clean air; the application preparation state is capped at 60 seconds, but sensor conditioning and baseline commissioning may take longer. The CO channel can be degraded during its longer stabilization interval. The 9 ppm nominal reference is a firmware assumption, not proof of clean or safe air.
5. Compare LCD Gxxx with PB0–PB2 using a compatible high-impedance instrument. Keep all suppression actuation disconnected during prototype validation.

## Hardware interface

| Device | 7-bit I2C address | Measurement |
|---|---|---|
| SHT40 | 0x44 | Temperature and relative humidity |
| SGP41 | 0x59 | VOC and NOx raw signals and derived indices |
| SCD41 | 0x62 | CO2, temperature, humidity |
| SPS30 | 0x69 | Particle mass, counts and typical size |
| SEN0466 | 0x74 | CO |
| LCD | 0x27 | Status and diagnostic pages |

I2C1 uses PA15 (SCL) and PB7 (SDA). PB0 is the most significant output bit; PB2 is the least significant. GPIO is nominal 3.3 V push-pull. Verify common ground, voltage compatibility and PCB routing before attaching instrumentation. Do not drive the output pins externally.

| State | PB0 | PB1 | PB2 | Code |
|---|---:|---:|---:|---|
| Unavailable/fault | 0 | 0 | 0 | 000 |
| Preparation | 0 | 0 | 1 | 001 |
| No fire (leading hypothesis) | 0 | 1 | 0 | 010 |
| A | 0 | 1 | 1 | 011 |
| B | 1 | 0 | 0 | 100 |
| C | 1 | 0 | 1 | 101 |
| D | 1 | 1 | 0 | 110 |
| K | 1 | 1 | 1 | 111 |

## Firmware behavior

- Live sensor acquisition, health/freshness checks, retries, filtering, history and baseline-relative features.
- Smoke-producing and low-particulate combustion evidence pathways.
- Literature-derived A/B CO/CO2 ratio comparison, provisional response profiles and particle features.
- Six normalized bench-ranking scores, with stable deterministic tie order N, A, B, C, D, K. Scores are relative weights, not calibrated probabilities. No minimum score is imposed for bench ranking. No-data or invalid frames are exceptions and do not publish a clear result.
- Consecutive score smoothing with reset on evidence/quality changes or gaps. GPIO reflects the selected rank. The LCD shows health in TGNPC order, winner, commanded GPIO, scores and rotating diagnostics. B: denotes bench mode; T denotes a tie. GPIO ERR indicates readback mismatch.
- On-chip baseline reference storage and automatic recovery where qualification permits. There is no automatic in-service erase of the saved reference.
- Optional diagnostic connection: this exact build has RAW1 UART logging enabled on USART3 TX PB10 at 115200 8N1. A receiver is not required. The separate PHX1 encoder and reference decoder are included but PHX1 is not the active stream in this release.

## Configuration and source layout

| Path | Purpose |
|---|---|
| Core/Src/sensor_manager.c | Sensor acquisition, health and recovery |
| Core/Src/phoenix_pipeline.c, sensor_filter.c, sensor_history.c | Measurement processing |
| Core/Src/baseline_manager.c, field_storage.c | Reference tracking and flash storage |
| Core/Src/feature_engine.c, fire_detector.c | Features and detection |
| Core/Src/field_policy.c, fire_classifier.c | Bench ranking and guarded classification |
| Core/Src/phoenix_app.c, output_manager.c | LCD, GPIO, runtime integration |
| Core/Inc/*_config.h | Configuration and thresholds |
| Core/Inc/phoenix_telemetry.h | Diagnostic output enable |
| Research/ | Reference dataset, audit and provisional profiles |
| Receiver/ | Diagnostic decoders and evaluation tools |
| Tests/ | Host regression and hardware acceptance guidance |
| Docs/ | Release notes, implementation and research history |

The existing configuration, including `PHOENIX_BENCH_RANKING=1`, `PHOENIX_BENCH_PROFILES=1` and `PHOENIX_TELEMETRY_ENABLED=1`, is unchanged from Stabilized. Do not alter the tested configuration merely to tidy the code.

## Verification and data collection

Run `sh Tests/run_host_checks.sh` with a host C compiler and Python 3 (Linux, WSL or suitable shell). See `Tests/RELEASE_HOST_RESULTS.txt` for the v1.0.0 rerun, `Tests/GPIO_ACCEPTANCE.md` for hardware acceptance and `Tests/VALIDATION_PLAN.md` for further validation. Decode raw logs with `python3 Receiver/raw_capture_decode.py capture.txt > readings.csv`. For debugger-only capture inspect `phoenix_trace` (16-frame ring). See `Receiver/RAW_CAPTURE_README.md`.

The user reported the Stabilized build passed their tests. No independent raw bench results or exact test coverage were supplied for this release, so this is recorded as user-reported prototype success rather than a measured accuracy claim. The final package changes documentation only: firmware sources and build settings are identical to the tested Stabilized archive. See `Docs/RELEASE_NOTES.md` and `Docs/SOURCE_SHA256.txt`.

## Known limitations

A/B/K overlap, and electrical energization (C) and metal identity (D) cannot be inferred reliably from these environmental sensors alone. Saturated measurements provide qualitative rather than numerical evidence. A static GPIO code cannot prove freshness. Neither a quiet hypothesis nor a high score establishes safe air or authorizes selection or discharge of suppressant. Physical receiver integration, held-out classification accuracy and complete system validation remain separate tasks.

For GitHub, track the project sources and documentation, not Debug, Release or local workspace files. The included host-check workflow belongs at the actual repository root. No remote push is part of this package.
>>>>>>> 6ece238 (Omar's Fire Classification code)
