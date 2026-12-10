#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT HUP INT TERM
output="$work/check"
sources="Core/Src/field_policy.c Core/Src/phoenix_monitor.c Core/Src/fire_detector.c Core/Src/feature_engine.c Core/Src/baseline_manager.c Core/Src/baseline_config.c Core/Src/phoenix_pipeline.c Core/Src/sensor_filter.c Core/Src/sensor_history.c Core/Src/phoenix_config.c Core/Src/output_manager.c"
cc -std=c11 -Wall -Wextra -Werror -DPHOENIX_BENCH_RANKING=0 -ICore/Inc Tests/advisory_continuous_test.c $sources -lm -o "$output"
"$output"
cc -std=c11 -Wall -Wextra -Werror -ICore/Inc Tests/bench_ranking_test.c $sources -lm -o "$output"
"$output"
cc -std=c11 -Wall -Wextra -Werror -ICore/Inc Tests/bench_pipeline_test.c $sources -lm -o "$output"
"$output"
cc -std=c11 -Wall -Wextra -Werror -DPHOENIX_BENCH_PROFILES=0 -ICore/Inc Tests/bench_pipeline_test.c $sources -lm -o "$output"
"$output"
cc -std=c11 -Wall -Wextra -Werror -ICore/Inc Tests/profile_test.c $sources -lm -o "$output"
"$output"

cc -std=c11 -Wall -Wextra -Werror -ICore/Inc Tests/telemetry_test.c Core/Src/phoenix_telemetry.c -lm -o "$output"
"$output" > "$work/packets.txt"
python3 Tests/receiver_test.py "$work/packets.txt"

python3 Tests/evaluate_test.py

cc -std=c11 -Wall -Wextra -Werror -ICore/Inc Tests/raw_capture_test.c Core/Src/phoenix_telemetry.c -lm -o "$output"
"$output" > "$work/raw.txt"
python3 Tests/raw_capture_test.py "$work/raw.txt"
