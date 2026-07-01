#!/usr/bin/env bash

set -euo pipefail

swam_find_artifact_root() {
  local start_dir="$1"
  local dir="$start_dir"

  while true; do
    if [[ -f "${dir}/README.md" && -d "${dir}/aflpp" && -d "${dir}/benchmarks" ]]; then
      echo "$dir"
      return 0
    fi

    local parent
    parent="$(cd "${dir}/.." && pwd)"
    if [[ "$parent" == "$dir" ]]; then
      return 1
    fi
    dir="$parent"
  done
}

swam_die() {
  echo "error: $*" >&2
  exit 1
}

swam_require_file() {
  local path="$1"
  [[ -f "$path" ]] || swam_die "file not found: $path"
}

swam_require_dir() {
  local path="$1"
  [[ -d "$path" ]] || swam_die "directory not found: $path"
}

swam_require_exec() {
  local path="$1"
  [[ -x "$path" ]] || swam_die "executable not found: $path"
}

swam_require_seed_dir() {
  local seed_dir="$1"
  swam_require_dir "$seed_dir"
  find "$seed_dir" -type f -name '*.wasm' -print -quit | read -r _ || \
    swam_die "no .wasm files in: $seed_dir"
}

swam_mkout() {
  local out_dir="$1"
  mkdir -p "$out_dir"
}
