#!/usr/bin/env python3
from __future__ import annotations

import argparse
import subprocess
import sys
from pathlib import Path


def parse_args(argv: list[str]) -> argparse.Namespace:
    parser = argparse.ArgumentParser(description="Generate and validate SWAM scenarios.")
    parser.add_argument("--out-dir", required=True, help="Output directory for generated wasm")
    parser.add_argument(
        "--scenario-gen",
        default=str(Path(__file__).resolve().parents[1] / "aflpp" / "custom_mutators" / "wasm" / "swam_scenario_gen"),
        help="Path to swam_scenario_gen executable",
    )
    parser.add_argument(
        "--ref-core",
        required=True,
        help="Path to the core WebAssembly reference interpreter (wasm)",
    )
    parser.add_argument(
        "--ref-threads",
        required=True,
        help="Path to the threads reference interpreter (wasm)",
    )
    parser.add_argument(
        "--timeout",
        type=float,
        default=5.0,
        help="Per-execution timeout in seconds (default: 5)",
    )
    parser.add_argument(
        "--invoke",
        default="main",
        help="Exported function to invoke (default: main)",
    )
    parser.add_argument(
        "--subset",
        help="Optional comma-separated list of scenario IDs to generate",
    )
    parser.add_argument(
        "--path-prepend",
        action="append",
        default=[],
        help="Prepend a directory to PATH before detecting runtimes (repeatable)",
    )
    parser.add_argument(
        "--include-details",
        action="store_true",
        help="Include best-effort per-runtime detail columns in CSV output",
    )
    return parser.parse_args(argv)


def run(cmd: list[str]) -> None:
    subprocess.run(cmd, check=True)


def main(argv: list[str]) -> int:
    args = parse_args(argv)

    out_dir = Path(args.out_dir).resolve()
    out_dir.mkdir(parents=True, exist_ok=True)

    scenario_gen = Path(args.scenario_gen).resolve()
    if not scenario_gen.exists():
        print(f"Error: scenario generator not found: {scenario_gen}", file=sys.stderr)
        return 1

    scenario_out = out_dir / "scenarios"
    scenario_out.mkdir(parents=True, exist_ok=True)

    if args.subset:
        for raw in args.subset.split(","):
            sid = raw.strip()
            if not sid:
                continue
            run([str(scenario_gen), "--out-dir", str(scenario_out), "--scenario", sid])
    else:
        run([str(scenario_gen), "--out-dir", str(scenario_out)])

    diff = Path(__file__).resolve().parent / "swam_differential.py"
    matrix_csv = out_dir / "runtime_vs_reference.csv"

    cmd = [
        sys.executable,
        str(diff),
        "--timeout",
        str(args.timeout),
        "--invoke",
        args.invoke,
        "--ref-core",
        str(Path(args.ref_core).resolve()),
        "--ref-threads",
        str(Path(args.ref_threads).resolve()),
        "--output",
        str(matrix_csv),
    ]
    if args.include_details:
        cmd.append("--include-details")
    for path_dir in args.path_prepend:
        cmd.extend(["--path-prepend", path_dir])
    cmd.append(str(scenario_out))
    run(cmd)

    print(f"Wrote matrix CSV: {matrix_csv}", file=sys.stderr)
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
