# Phoenix v1.0.0 — release record

Date: 2026-12-09. Base: `Phoenix_UGV_Stabilized.zip`.

Release decision: freeze the working source rather than introduce last-minute refactors. The user reported that the code passed everything they tested; individual test records were not supplied. Version is recorded in the repository `VERSION` file, not embedded into the executable, to avoid changing tested behavior.

Host regression: rerun from the extracted release base with all checks passing. See `Tests/RELEASE_HOST_RESULTS.txt`. Tests exercise software and synthetic inputs; they do not establish physical fire-class accuracy. No ARM toolchain was available for an independent rebuild. No target ELF is included. The user must build locally in CubeIDE.

The original source, configuration headers, vendor drivers, startup assembly, linker scripts, CubeIDE project metadata, tests, scripts and reference dataset are unchanged. `SOURCE_SHA256.txt` lists SHA-256 digests of every original non-document file preserved from the Stabilized ZIP. Packaging verification checks all original entries except the two refreshed READMEs; there are no changes to functional files. Historical notes retained separately.

The default configuration is a live bench-ranking prototype with provisional scores and read-only outputs. Do not connect an actuator to those outputs. Operational readiness and independent classification validation remain outside the scope of v1.0.0.

Git: no remote commit or push performed. Review changes in your existing clone, check the diff and avoid overwriting unrelated repository work. Stage the project source, documentation and host tests; keep generated build products out. Use the existing repository branch and place `.github/workflows/host-checks.yml` at repository root if the project is nested. Suggested commit message: `Release Phoenix UGV v1.0.0 prototype`.
