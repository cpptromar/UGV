# Quick GPIO acceptance (disconnected bench)

1. Extract/import the full project, clean, build, flash. No changes to CubeIDE pin or clock configuration. Keep all actuation physically disconnected. Start in independently verified clean air; first baseline commissioning can exceed the 60-second application preparation cap.
2. Use a high-impedance multimeter or 3.3 V-compatible logic analyzer with common ground; confirm PB0 is MSB, PB2 LSB. A high is nominally 3.3 V. Do not drive these push-pull pins externally. Check LCD Gxxx against measured levels. Optional debugger expressions: `phoenix_gpio_commanded`, `phoenix_gpio_observed`, `phoenix_gpio_mismatch_count`, `phoenix_trace`.
3. Expect 001 while preparing with no usable data, 000 when no usable data remains after preparation or a failed frame, 010 for a quiet winning hypothesis. With usable sensor evidence, the live normalized ranking selects 010–111. The LCD B: prefix denotes bench mode and T denotes tie. G is commanded, not a physical measurement; GPIO ERR indicates detected readback mismatch. Reset/fatal errors can also cause 000. No automatic self-test/cycling is enabled.
4. Verify all encodings independently with a suitable logic instrument before relying on the interface. Host checks cover all 8 encodings, not physical electrical behavior or C/D/K discrimination. A read-only receiver must not treat ties or no-fire guesses as safe air, and must never trigger suppression. Use controlled approved trials or prerecorded replay with independent labels. Raw CSV capture on optional PB10 remains enabled; no UART cable required.
5. For external operational integration set `PHOENIX_BENCH_RANKING=0`, rebuild, and independently validate receiver freshness, wiring, classification and safe inhibit logic. The guarded build intentionally withholds unresolved results. Neither build is an autonomous suppression controller.

| State | PB0 | PB1 | PB2 |
|---|---|---|---|
| Unavailable | 0 | 0 | 0 |
| Preparation | 0 | 0 | 1 |
| N | 0 | 1 | 0 |
| A | 0 | 1 | 1 |
| B | 1 | 0 | 0 |
| C | 1 | 0 | 1 |
| D | 1 | 1 | 0 |
| K | 1 | 1 | 1 |
