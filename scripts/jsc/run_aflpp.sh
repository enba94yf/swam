#!/usr/bin/env bash

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
source "${SCRIPT_DIR}/../lib/common.sh"

ROOT_DIR="$(swam_find_artifact_root "$SCRIPT_DIR")" || swam_die "cannot locate artifact root from: $SCRIPT_DIR"

RUNTIME_NAME="jsc"

AFL_DIR="${AFL_DIR:-${ROOT_DIR}/aflpp}"
AFL_FUZZ="${AFL_DIR}/afl-fuzz"
MUTATOR_SO="${MUTATOR_SO:-${AFL_DIR}/custom_mutators/wasm/libwasmmutator.so}"
HARNESS_JS="${HARNESS_JS:-${SCRIPT_DIR}/harness/jsc_harness.js}"

TARGET_BIN="${TARGET_BIN:-}"
OUT_DIR="${OUT_DIR:-${ROOT_DIR}/out/${RUNTIME_NAME}/afl-$(date +%y%m%d%H%M)}"
SWAM_MARKERS_FILE="${SWAM_MARKERS_FILE:-${OUT_DIR}/swam_markers.txt}"

TIMEOUT_MS="${TIMEOUT_MS:-250}"
MAX_TIME_SEC="${MAX_TIME_SEC:-259200}"
EXTRA_AFL_OPTS="${EXTRA_AFL_OPTS:-}"

usage() {
  cat <<'EOF'
Usage: run_aflpp.sh [--no-ui] [--resume] [--continue] [--out-dir DIR] [--target BIN] [seeds_dir]
  --no-ui      set AFL_NO_UI=1
  --resume     keep existing OUT_DIR if present
  --continue   continue from existing OUT_DIR (uses: afl-fuzz -i - and AFL_AUTORESUME=1)
  --out-dir    override OUT_DIR
  --target     set TARGET_BIN
  seeds_dir    path to a seed corpus containing *.wasm (required unless --continue)
Env vars:
  AFL_DIR, MUTATOR_SO, TARGET_BIN, HARNESS_JS
  SWAM_RUNTIME (default: jsc), SWAM_MARKERS_FILE
  TIMEOUT_MS, MAX_TIME_SEC, EXTRA_AFL_OPTS
EOF
}

KEEP_OUTPUT=0
CONTINUE=0
SEED_DIR="${SEED_DIR:-}"

while [[ $# -gt 0 ]]; do
  case "$1" in
    --no-ui) export AFL_NO_UI=1; shift ;;
    --resume) KEEP_OUTPUT=1; shift ;;
    --continue) CONTINUE=1; KEEP_OUTPUT=1; shift ;;
    --out-dir) OUT_DIR="$2"; shift 2 ;;
    --target) TARGET_BIN="$2"; shift 2 ;;
    -h|--help) usage; exit 0 ;;
    *)
      if [[ -z "${SEED_DIR}" ]]; then
        SEED_DIR="$1"
        shift
      else
        swam_die "unknown arg: $1"
      fi
      ;;
  esac
done

swam_require_exec "$AFL_FUZZ"
[[ -n "$TARGET_BIN" ]] || swam_die "TARGET_BIN is required (use --target or env var)"
swam_require_exec "$TARGET_BIN"
swam_require_exec "$MUTATOR_SO"
swam_require_file "$HARNESS_JS"

if [[ $CONTINUE -eq 0 ]]; then
  [[ -n "$SEED_DIR" ]] || { usage; swam_die "seeds_dir is required"; }
  swam_require_seed_dir "$SEED_DIR"
else
  export AFL_AUTORESUME=1
fi

if [[ -d "$OUT_DIR" && $KEEP_OUTPUT -eq 0 ]]; then
  rm -rf "$OUT_DIR"
fi
swam_mkout "$OUT_DIR"

export AFL_CUSTOM_MUTATOR_LIBRARY="$MUTATOR_SO"
export AFL_CUSTOM_MUTATOR_ONLY=1
export AFL_FAST_CAL=1
export SWAM_RUNTIME="${SWAM_RUNTIME:-$RUNTIME_NAME}"
export SWAM_MARKERS_FILE

INPUT_SPEC="$SEED_DIR"
if [[ $CONTINUE -eq 1 ]]; then
  INPUT_SPEC="-"
fi

exec "$AFL_FUZZ" \
  -i "$INPUT_SPEC" \
  -o "$OUT_DIR" \
  -t "$TIMEOUT_MS" \
  -V "$MAX_TIME_SEC" \
  ${EXTRA_AFL_OPTS} \
  -- "$TARGET_BIN" \
    -s \
    --useJIT=false \
    --useConcurrentGC=false \
    --useStochasticMutatorScheduler=false \
    --forceWeakRandomSeed=true \
    --forcedWeakRandomSeed=1 \
    --numberOfWasmCompilerThreads=1 \
    --useWasm=true \
    --useWasmOSR=false \
    --failToCompileWasmCode=true \
    --useWasmIPInt=true \
    --useWasmIPIntPrologueOSR=false \
    --useWasmIPIntLoopOSR=false \
    --useWasmIPIntEpilogueOSR=false \
    --useWasmFastMemory=false \
    --useWasmIPIntSIMD=true \
    --useWasmSIMD=true \
    --useWasmTailCalls=true \
    --useWasmJSStringBuiltins=true \
    --useWasmMemoryToBufferAPIs=true \
    "$HARNESS_JS" -- @@ "$SWAM_MARKERS_FILE"
