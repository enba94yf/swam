# Fuzzing Scripts

This directory contains AFL++ runner scripts for the 8 runtime benchmarks.

## Prerequisites

- Build AFL++ and the SWAM custom mutator as described in `README.md`.
- Provide an AFL-instrumented runtime binary for each benchmark runtime.

## Common environment variables
- `AFL_DIR`: path to the AFL++ directory (default: `<artifact>/aflpp`)
- `MUTATOR_SO`: path to `libwasmmutator.so`
- `TARGET_BIN`: path to the runtime binary to fuzz (required by the runner scripts)
- `TIMEOUT_MS`: `afl-fuzz -t` timeout in milliseconds (default: `250`)
- `MAX_TIME_SEC`: `afl-fuzz -V` maximum fuzzing time in seconds (default: `259200`)
- `EXTRA_AFL_OPTS`: extra `afl-fuzz` arguments inserted before `--`
- `SWAM_RUNTIME`: runtime capability profile name (default: set per script, may be overridden)
- `AFL_AUTORESUME`: set by `--continue` to avoid interactive prompts
- `SWAM_MARKERS_FILE`: marker output path used by JS harnesses (default: `<out_dir>/swam_markers.txt`)

## Notes on SWAM markers

SWAM injects exported marker globals (`__swam_marker_before`, `__swam_marker_after`). For the JS shell runtimes (JSC, SpiderMonkey, V8), the scripts use a small JS harness that writes the marker values to a file. The scripts set `SWAM_MARKERS_FILE` to a per-output-path file to avoid cross-run interference.
