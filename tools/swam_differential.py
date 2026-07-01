#!/usr/bin/env python3
from __future__ import annotations

import argparse
import csv
import os
import shutil
import signal
import subprocess
import sys
import tempfile
import math
import re
from dataclasses import dataclass
from enum import Enum
from pathlib import Path
from re import Pattern, compile as re_compile
from typing import Optional

SCRIPT_DIR = Path(__file__).resolve().parent
RET_MARKER_RE: Pattern[str] = re_compile(r"^\s*SWAM_RET:\s*(?P<value>.+?)\s*$")
WASM_INTERP_RET_RE: Pattern[str] = re_compile(
    r"^\s*main\(\)\s*=>\s*(?P<value>.+?)\s*$", flags=0
)
TYPED_VALUE_RE: Pattern[str] = re_compile(
    r"^(?P<type>[a-zA-Z0-9_]+)\s*:\s*(?P<value>.+?)\s*$", flags=0
)
SPEC_RET_RE: Pattern[str] = re_compile(
    r"^\s*(?P<values>.+?)\s*:\s*(?:\[(?P<types_br>.+?)\]|(?P<types_simple>[a-zA-Z0-9_ ]+))\s*$",
    flags=0,
)


class Outcome(Enum):
    CRASH = "CRASH"
    TRAP = "TRAP"
    NO_TRAP = "NO_TRAP"
    TIMEOUT = "TIMEOUT"
    ERROR = "ERROR"
    UNSUPPORTED = "UNSUPPORTED"


@dataclass(frozen=True)
class RuntimeConfig:
    name: str
    command: tuple[str, ...]
    trap_patterns: tuple[str, ...]
    kind: str = "native"  # native | js | spec-ref


@dataclass(frozen=True)
class BugMetadata:
    file_name: str
    case_id: str
    scenario: str
    layout: str
    expected: str
    tag: str


@dataclass(frozen=True)
class RunResult:
    outcome: Outcome
    returncode: Optional[int]
    signal_name: Optional[str] = None
    value: Optional[str] = None
    detail: Optional[str] = None

    @property
    def label(self) -> str:
        return self.outcome.value


RUNTIMES: tuple[RuntimeConfig, ...] = (
    RuntimeConfig(
        "wasm3",
        ("wasm3", "--func", "{invoke}", "{file}"),
        ("trap",),
    ),
    RuntimeConfig(
        "wamr",
        ("iwasm", "--function", "{invoke}", "{file}"),
        ("exception", "trap"),
    ),
    RuntimeConfig(
        "wasmtime",
        (
            "wasmtime",
            "run",
            "-W",
            "threads=y",
            "-W",
            "simd=y",
            "-W",
            "bulk-memory=y",
            "-W",
            "reference-types=y",
            "-W",
            "multi-value=y",
            "--invoke",
            "{invoke}",
            "{file}",
        ),
        ("wasm trap", "trap"),
    ),
    RuntimeConfig(
        "wasmer",
        (
            "wasmer",
            "run",
            "--cranelift",
            "--enable-bulk-memory",
            "--enable-multi-value",
            "--enable-extended-const",
            "--enable-simd",
            "--enable-relaxed-simd",
            "--enable-reference-types",
            "--disable-cache",
            "--invoke",
            "{invoke}",
            "{file}",
        ),
        ("runtimeerror", "trap"),
    ),
    RuntimeConfig(
        "wasm-interp",
        ("wasm-interp", "--enable-all", "--run-all-exports", "{file}"),
        ("trap", "error", "unreachable executed"),
    ),
    RuntimeConfig(
        "v8",
        ("d8", str(SCRIPT_DIR / "wasm_runner_d8.js"), "--", "{file}"),
        ("trap",),
        kind="js",
    ),
    RuntimeConfig(
        "jsc",
        ("jsc", str(SCRIPT_DIR / "wasm_runner_jsc.js"), "--", "{file}"),
        ("trap",),
        kind="js",
    ),
    RuntimeConfig(
        "spidermonkey",
        ("js", str(SCRIPT_DIR / "wasm_runner_sm.js"), "{file}"),
        ("trap",),
        kind="js",
    ),
)


FILENAME_RE: Pattern[str] = re_compile(
    r"^id:(?P<id>[^,]+),scenario:(?P<scenario>[^,]+),"
    r"layout:(?P<layout>[^,]+),expected:(?P<expected>[^,]+),"
    r"tag:(?P<tag>.+)\.wasm$"
)


def detect_runtimes() -> list[RuntimeConfig]:
    available: list[RuntimeConfig] = []
    seen_names: set[str] = set()
    for config in RUNTIMES:
        if config.name in seen_names:
            continue
        if shutil.which(config.command[0]):
            available.append(config)
            seen_names.add(config.name)
    return available


def signal_name_from_returncode(returncode: int) -> Optional[str]:
    if returncode >= 0:
        return None
    try:
        return signal.Signals(-returncode).name
    except ValueError:
        return f"SIG{-returncode}"

def module_uses_threads_feature(wasm_bytes: bytes) -> bool:
    # Minimal heuristic: atomic instructions use opcode 0xFE.
    return b"\xfe" in wasm_bytes

def render_spec_binary_wast(wasm_path: Path) -> str:
    data = wasm_path.read_bytes()

    # Encode as escaped bytes in quoted strings. Keep chunks modest to avoid
    # extremely long lines.
    def chunk_bytes(bs: bytes, n: int) -> list[bytes]:
        return [bs[i : i + n] for i in range(0, len(bs), n)]

    def escape_chunk(ch: bytes) -> str:
        return "".join(f"\\{b:02x}" for b in ch)

    chunks = chunk_bytes(data, 64)
    lines = ["(module binary"]
    for ch in chunks:
        lines.append(f'  "{escape_chunk(ch)}"')
    lines.append(")")
    lines.append('(invoke "{invoke}")')
    return "\n".join(lines) + "\n"

def first_nonempty_line(text: str) -> Optional[str]:
    for line in (text or "").splitlines():
        stripped = line.strip()
        if stripped:
            return stripped
    return None

def run_spec_reference(interpreter_path: Path,
                       wasm_path: Path,
                       timeout: float,
                       invoke: str) -> RunResult:
    try:
        wast_text = render_spec_binary_wast(wasm_path).replace("{invoke}", invoke)
    except OSError:
        return RunResult(Outcome.ERROR, None)

    with tempfile.TemporaryDirectory(prefix="swam_ref_") as tmpdir:
        wast_path = Path(tmpdir) / "run.wast"
        try:
            wast_path.write_text(wast_text, encoding="utf-8")
        except OSError:
            return RunResult(Outcome.ERROR, None)

        cmd = [str(interpreter_path), str(wast_path)]
        try:
            result = subprocess.run(
                cmd,
                capture_output=True,
                text=True,
                errors="replace",
                timeout=timeout,
                check=False,
            )
        except subprocess.TimeoutExpired:
            return RunResult(Outcome.TIMEOUT, None)
        except FileNotFoundError:
            return RunResult(Outcome.ERROR, None)
        except OSError:
            return RunResult(Outcome.ERROR, None)

    combined_output = (result.stderr or "") + "\n" + (result.stdout or "")
    combined_output_lower = combined_output.lower()
    for pattern in ("trap", "unreachable executed"):
        if pattern in combined_output_lower:
            return RunResult(
                Outcome.TRAP,
                result.returncode,
                value=None,
                detail=first_nonempty_line(combined_output),
            )

    if result.returncode < 0:
        return RunResult(
            Outcome.CRASH,
            result.returncode,
            signal_name=signal_name_from_returncode(result.returncode),
            detail=first_nonempty_line(combined_output),
        )
    if result.returncode != 0:
        return RunResult(
            Outcome.ERROR,
            result.returncode,
            value=None,
            detail=first_nonempty_line(combined_output),
        )

    ret_value = None
    for line in combined_output.splitlines():
        match = SPEC_RET_RE.match(line.strip())
        if match:
            ret_value = match.group("values").strip()
            break

    return RunResult(Outcome.NO_TRAP, 0, value=ret_value, detail=None)

def _try_parse_int(token: str) -> Optional[int]:
    token = token.strip()
    if not token:
        return None
    try:
        # base=0 handles 0x... as well as decimal.
        return int(token, 0)
    except ValueError:
        return None

def _try_parse_float(token: str) -> Optional[float]:
    token = token.strip()
    if not token:
        return None
    low = token.lower()
    if low in ("nan", "+nan", "-nan"):
        return float("nan")
    if low in ("inf", "+inf", "infinity", "+infinity"):
        return float("inf")
    if low in ("-inf", "-infinity"):
        return float("-inf")
    try:
        return float(token)
    except ValueError:
        return None

def _parse_numeric_sequence(value: str) -> Optional[list[object]]:
    value = value.strip()
    if not value:
        return None

    tokens = [tok.strip().rstrip(",") for tok in value.split()]
    if not tokens:
        return None

    parsed: list[object] = []
    for tok in tokens:
        # Heuristic: prefer float when token contains a decimal point or exponent
        # or explicitly indicates NaN/Inf.
        low = tok.lower()
        prefer_float = (
            "." in tok
            or "e" in low
            or "nan" in low
            or "inf" in low
        )
        if prefer_float:
            f = _try_parse_float(tok)
            if f is None:
                return None
            parsed.append(f)
            continue

        i = _try_parse_int(tok)
        if i is not None:
            parsed.append(i)
            continue

        f = _try_parse_float(tok)
        if f is None:
            return None
        parsed.append(f)

    return parsed

def values_equivalent(a: Optional[str], b: Optional[str]) -> bool:
    if a is None or b is None:
        return False
    if a == b:
        return True

    seq_a = _parse_numeric_sequence(a)
    seq_b = _parse_numeric_sequence(b)
    if seq_a is None or seq_b is None:
        return False
    if len(seq_a) != len(seq_b):
        return False

    for va, vb in zip(seq_a, seq_b, strict=True):
        if isinstance(va, int) and isinstance(vb, int):
            if va != vb:
                return False
            continue

        fa = float(va)
        fb = float(vb)
        if math.isnan(fa) and math.isnan(fb):
            continue
        if math.isinf(fa) or math.isinf(fb):
            if fa != fb:
                return False
            continue

        # Numeric comparison for floats. The tolerance is intentionally small,
        # only meant to remove formatting-only differences like "1.5" vs
        # "1.500000".
        if not math.isclose(fa, fb, rel_tol=0.0, abs_tol=1e-6):
            return False

    return True


def classify_verdict_vs_reference_result(
    outcomes: dict[str, RunResult], reference: RunResult
) -> str:
    if reference.outcome in (Outcome.TIMEOUT, Outcome.ERROR):
        return "SKIP"
    if reference.outcome == Outcome.CRASH:
        return "DIVERGE"

    any_timeout = False
    for result in outcomes.values():
        if result.outcome == Outcome.TIMEOUT:
            any_timeout = True
            continue
        if result.outcome == Outcome.UNSUPPORTED:
            continue
        if result.outcome == Outcome.ERROR:
            return "DIVERGE"
        if result.outcome == Outcome.CRASH:
            return "DIVERGE"
        if result.outcome != reference.outcome:
            return "DIVERGE"
        if (
            reference.outcome == Outcome.NO_TRAP
            and reference.value is not None
            and result.outcome == Outcome.NO_TRAP
            and result.value is not None
            and not values_equivalent(result.value, reference.value)
        ):
            return "DIVERGE"
    return "SKIP" if any_timeout else "CONSISTENT"


def run_module(config: RuntimeConfig, wasm_path: Path, timeout: float) -> RunResult:
    cmd = [arg.replace("{file}", str(wasm_path)) for arg in config.command]

    try:
        result = subprocess.run(
            cmd,
            capture_output=True,
            text=True,
            errors="replace",
            timeout=timeout,
            check=False,
        )
    except subprocess.TimeoutExpired:
        return RunResult(Outcome.TIMEOUT, None)
    except FileNotFoundError:
        return RunResult(Outcome.ERROR, None)
    except OSError:
        return RunResult(Outcome.ERROR, None)

    combined_output = (result.stderr or "") + "\n" + (result.stdout or "")

    if result.returncode < 0:
        return RunResult(
            Outcome.CRASH,
            result.returncode,
            signal_name=signal_name_from_returncode(result.returncode),
            detail=first_nonempty_line(combined_output),
        )

    combined_output_lower = combined_output.lower()
    for pattern in config.trap_patterns:
        if pattern.lower() in combined_output_lower:
            return RunResult(
                Outcome.TRAP,
                result.returncode,
                value=None,
                detail=first_nonempty_line(combined_output),
            )

    if result.returncode != 0:
        return RunResult(
            Outcome.ERROR,
            result.returncode,
            value=None,
            detail=first_nonempty_line(combined_output),
        )

    # Successful run (NO_TRAP). Extract return value if available.
    ret_value = None
    for line in combined_output.splitlines():
        match = RET_MARKER_RE.match(line)
        if match:
            ret_value = match.group("value").strip()
            break

    if ret_value is None:
        # Minimal fallback return-value extraction for native CLIs.
        # This is intentionally heuristic: it only aims to support the common
        # "single scalar return from exports.main()" case used in offline triage.
        lines = [line.strip() for line in combined_output.splitlines()]
        lines = [line for line in lines if line]

        if config.name == "wasm-interp":
            for line in lines:
                match = WASM_INTERP_RET_RE.match(line)
                if match:
                    candidate = match.group("value").strip()
                    typed = TYPED_VALUE_RE.match(candidate)
                    ret_value = typed.group("value").strip() if typed else candidate
                    break
        elif config.name in ("wasmtime", "wasmer"):
            # wasmtime may emit warnings on stderr; take the last "clean" line.
            for line in reversed(lines):
                low = line.lower()
                if low.startswith("warning:"):
                    continue
                ret_value = line
                break

    return RunResult(Outcome.NO_TRAP, 0, value=ret_value, detail=None)


def parse_filename(filename: str) -> Optional[BugMetadata]:
    match = FILENAME_RE.match(filename)
    if not match:
        return None

    return BugMetadata(
        file_name=filename,
        case_id=match.group("id"),
        scenario=match.group("scenario"),
        layout=match.group("layout"),
        expected=match.group("expected"),
        tag=match.group("tag"),
    )


@dataclass(frozen=True)
class RuntimeProfile:
    name: str
    proposals: int
    excluded_opclasses: frozenset[int]


@dataclass(frozen=True)
class ScenarioMeta:
    case_id: str
    proposal: str
    op_class: int


PROPOSAL_NAME_TO_CONSTANT: dict[str, str] = {
    "mvp": "SWAM_PROPOSAL_MVP",
    "threads": "SWAM_PROPOSAL_THREADS",
    "simd": "SWAM_PROPOSAL_SIMD",
    "bulk": "SWAM_PROPOSAL_BULK",
    "memory64": "SWAM_PROPOSAL_MEMORY64",
    "multi_mem": "SWAM_PROPOSAL_MULTI_MEM",
}


def _read_text(path: Path) -> Optional[str]:
    try:
        return path.read_text(encoding="utf-8", errors="replace")
    except OSError:
        return None


def parse_swam_proposal_bits(profile_h: Path) -> dict[str, int]:
    text = _read_text(profile_h)
    if text is None:
        return {}
    bits: dict[str, int] = {}
    pattern = re_compile(r"^\s*(SWAM_PROPOSAL_[A-Z0-9_]+)\s*=\s*1U\s*<<\s*(\d+)\s*,?\s*$")
    for line in text.splitlines():
        m = pattern.match(line)
        if not m:
            continue
        bits[m.group(1)] = 1 << int(m.group(2))
    return bits


def parse_swam_opclass_enum(scenarios_h: Path) -> dict[str, int]:
    text = _read_text(scenarios_h)
    if text is None:
        return {}

    start = text.find("typedef enum {")
    if start < 0:
        return {}
    # Find the SwamOpClass enum block specifically.
    marker = "} SwamOpClass;"
    end = text.find(marker)
    if end < 0:
        return {}
    block = text[: end + len(marker)]
    # Locate the last enum block before the marker; this matches the file layout.
    # This is intentionally simple: it avoids implementing a C parser.
    enum_start = block.rfind("typedef enum {")
    if enum_start < 0:
        return {}
    enum_body = block[enum_start:]

    lines = enum_body.splitlines()
    # Extract identifiers between '{' and '}'.
    in_body = False
    names: list[str] = []
    for line in lines:
        if "{" in line:
            in_body = True
            continue
        if "}" in line:
            break
        if not in_body:
            continue
        raw = line.split("//", 1)[0].strip()
        raw = raw.split("/*", 1)[0].strip()
        raw = raw.rstrip(",").strip()
        if not raw:
            continue
        if not raw.startswith("SWAM_OPCLASS_"):
            continue
        names.append(raw)
    return {name: idx for idx, name in enumerate(names)}


def parse_swam_profiles(profile_c: Path,
                        proposal_bits: dict[str, int],
                        opclass_enum: dict[str, int]) -> dict[str, RuntimeProfile]:
    text = _read_text(profile_c)
    if text is None:
        return {}

    excluded_arrays: dict[str, frozenset[int]] = {}
    arr_pat = re_compile(
        r"static\s+const\s+SwamOpClass\s+(?P<name>[a-zA-Z0-9_]+)\s*\[\]\s*=\s*\{(?P<body>.*?)\}\s*;",
        flags=re.DOTALL,
    )
    for m in arr_pat.finditer(text):
        arr_name = m.group("name")
        body = m.group("body")
        opclasses: set[int] = set()
        for token in body.replace("\n", " ").split(","):
            ident = token.strip()
            if not ident:
                continue
            ident = ident.split("//", 1)[0].strip()
            ident = ident.split("/*", 1)[0].strip()
            if not ident:
                continue
            if ident not in opclass_enum:
                continue
            opclasses.add(opclass_enum[ident])
        excluded_arrays[arr_name] = frozenset(opclasses)

    prof_pat = re_compile(
        r"\{\s*\"(?P<name>[^\"]+)\"\s*,\s*(?P<props>[^,]+?)\s*,\s*(?P<excluded>[^,]+?)\s*,",
        flags=re.DOTALL,
    )
    profiles: dict[str, RuntimeProfile] = {}
    for m in prof_pat.finditer(text):
        name = m.group("name").strip()
        props_expr = " ".join(m.group("props").split())
        excluded_ref = m.group("excluded").strip()

        proposals = 0
        for part in props_expr.split("|"):
            token = part.strip()
            if not token:
                continue
            token = token.strip("()")
            if token in proposal_bits:
                proposals |= proposal_bits[token]

        excluded = frozenset()
        if excluded_ref != "NULL":
            excluded = excluded_arrays.get(excluded_ref, frozenset())

        if name and name not in profiles:
            profiles[name] = RuntimeProfile(name=name, proposals=proposals, excluded_opclasses=excluded)

    return profiles


def load_runtime_profiles() -> tuple[dict[str, RuntimeProfile], dict[str, int]]:
    swam_root = SCRIPT_DIR.parent
    wasm_dir = swam_root / "aflpp" / "custom_mutators" / "wasm"
    profile_h = wasm_dir / "swam_profile.h"
    profile_c = wasm_dir / "swam_profile.c"
    scenarios_h = wasm_dir / "swam_scenarios.h"

    proposal_bits = parse_swam_proposal_bits(profile_h)
    opclass_enum = parse_swam_opclass_enum(scenarios_h)
    if not proposal_bits or not opclass_enum:
        return {}, {}
    return parse_swam_profiles(profile_c, proposal_bits, opclass_enum), proposal_bits


def load_scenario_meta(meta_csv: Path) -> dict[str, ScenarioMeta]:
    if not meta_csv.is_file():
        return {}
    try:
        with meta_csv.open("r", encoding="utf-8", newline="") as f:
            rows = list(csv.DictReader(f))
    except OSError:
        return {}
    out: dict[str, ScenarioMeta] = {}
    for r in rows:
        case_id = (r.get("id") or "").strip()
        if not case_id:
            continue
        case_id = case_id.zfill(6)
        proposal = (r.get("proposal") or "").strip().lower()
        try:
            op_class = int((r.get("op_class") or "").strip())
        except ValueError:
            continue
        out[case_id] = ScenarioMeta(case_id=case_id, proposal=proposal, op_class=op_class)
    return out


def scenario_supported_by_runtime(profile: Optional[RuntimeProfile],
                                 proposal_bits: dict[str, int],
                                 scenario: ScenarioMeta) -> bool:
    if profile is None:
        return True
    const_name = PROPOSAL_NAME_TO_CONSTANT.get(scenario.proposal)
    required = proposal_bits.get(const_name, 0) if const_name else 0
    if required and (profile.proposals & required) == 0:
        return False
    if scenario.op_class in profile.excluded_opclasses:
        return False
    return True


def build_table(headers: list[str], rows: list[list[str]]) -> str:
    widths = []
    for column_index, header in enumerate(headers):
        column_lengths = [len(header)]
        column_lengths.extend(len(row[column_index]) for row in rows)
        widths.append(max(column_lengths))

    def render_row(values: list[str]) -> str:
        return " | ".join(
            value.ljust(widths[index]) for index, value in enumerate(values)
        )

    separator = "-+-".join("-" * width for width in widths)
    output = [render_row(headers), separator]
    output.extend(render_row(row) for row in rows)
    return "\n".join(output)


def classify_verdict_all(outcomes: dict[str, RunResult]) -> str:
    real_outcomes = {
        name: result.outcome
        for name, result in outcomes.items()
        if result.outcome not in (Outcome.TIMEOUT, Outcome.ERROR, Outcome.UNSUPPORTED)
    }
    if not real_outcomes:
        return "SKIP"
    if any(outcome == Outcome.CRASH for outcome in real_outcomes.values()):
        return "DIVERGE"
    if len(set(real_outcomes.values())) > 1:
        return "DIVERGE"
    if next(iter(real_outcomes.values())) == Outcome.NO_TRAP:
        values = [
            result.value
            for result in outcomes.values()
            if result.outcome == Outcome.NO_TRAP and result.value is not None
        ]
        if len(values) >= 2 and len(set(values)) > 1:
            return "DIVERGE"
    return "CONSISTENT"


def classify_verdict_vs_reference(
    outcomes: dict[str, RunResult], reference: str
) -> str:
    ref = outcomes.get(reference)
    if ref is None or ref.outcome in (Outcome.TIMEOUT, Outcome.ERROR):
        return "SKIP"
    if ref.outcome == Outcome.CRASH:
        return "DIVERGE"

    any_timeout = False
    for name, result in outcomes.items():
        if name == reference:
            continue
        if result.outcome == Outcome.TIMEOUT:
            any_timeout = True
            continue
        if result.outcome == Outcome.UNSUPPORTED:
            continue
        if result.outcome == Outcome.ERROR:
            return "DIVERGE"
        if result.outcome == Outcome.CRASH:
            return "DIVERGE"
        if result.outcome != ref.outcome:
            return "DIVERGE"
        if (ref.outcome == Outcome.NO_TRAP and ref.value is not None and
                result.outcome == Outcome.NO_TRAP and result.value is not None and
                not values_equivalent(result.value, ref.value)):
            return "DIVERGE"

    return "SKIP" if any_timeout else "CONSISTENT"


def write_csv(
    output_path: Path,
    runtime_names: list[str],
    records: list[
        tuple[
            Optional[BugMetadata],
            Path,
            Optional[RunResult],
            dict[str, RunResult],
            str,
        ]
    ],
    include_reference: bool,
    include_details: bool,
) -> None:
    output_path.parent.mkdir(parents=True, exist_ok=True)

    fieldnames = ["file"]
    fieldnames.extend(["scenario", "layout", "expected", "tag"])
    if include_reference:
        fieldnames.extend(["reference_outcome", "reference_value"])
        if include_details:
            fieldnames.append("reference_detail")
    fieldnames.extend(f"{name}_outcome" for name in runtime_names)
    fieldnames.extend(f"{name}_value" for name in runtime_names)
    if include_details:
        fieldnames.extend(f"{name}_detail" for name in runtime_names)
    fieldnames.append("verdict")

    with output_path.open("w", newline="", encoding="utf-8") as csv_file:
        writer = csv.DictWriter(csv_file, fieldnames=fieldnames)
        writer.writeheader()
        for metadata, wasm_path, reference_result, outcomes, verdict in records:
            row = {
                "file": wasm_path.name,
                "scenario": metadata.scenario if metadata else "",
                "layout": metadata.layout if metadata else "",
                "expected": metadata.expected if metadata else "",
                "tag": metadata.tag if metadata else "",
                "verdict": verdict,
            }
            if include_reference:
                row["reference_outcome"] = (
                    reference_result.label if reference_result else ""
                )
                row["reference_value"] = (
                    reference_result.value if reference_result and reference_result.value is not None else ""
                )
                if include_details:
                    row["reference_detail"] = (
                        reference_result.detail if reference_result and reference_result.detail is not None else ""
                    )
            for name in runtime_names:
                row[f"{name}_outcome"] = outcomes[name].label
                row[f"{name}_value"] = outcomes[name].value or ""
                if include_details:
                    row[f"{name}_detail"] = outcomes[name].detail or ""
            writer.writerow(row)


def parse_args(argv: list[str]) -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description=(
            "Re-execute Wasm modules across multiple runtimes and report "
            "trap/no-trap divergences."
        )
    )
    parser.add_argument("modules_dir", help="Directory containing *.wasm files")
    parser.add_argument(
        "--timeout",
        type=float,
        default=5.0,
        help="Per-execution timeout in seconds (default: 5)",
    )
    parser.add_argument(
        "--reference",
        default="wasm-interp",
        help=(
            "Reference runtime name for agreement checks (default: wasm-interp). "
            "Ignored when --ref-core/--ref-threads is provided."
        ),
    )
    parser.add_argument(
        "--no-reference",
        action="store_true",
        help="Do not use a reference runtime; compare all detected runtimes",
    )
    parser.add_argument(
        "--output",
        help="Optional CSV output path",
    )
    parser.add_argument(
        "--include-details",
        action="store_true",
        help="Include best-effort per-runtime detail columns in CSV output",
    )
    parser.add_argument(
        "--no-profile-filter",
        action="store_true",
        help=(
            "Disable runtime-profile based filtering of unsupported scenarios "
            "(when scenario_meta.csv is available)"
        ),
    )
    parser.add_argument(
        "--path-prepend",
        action="append",
        default=[],
        help="Prepend a directory to PATH before detecting runtimes (repeatable)",
    )
    parser.add_argument(
        "--invoke",
        default="main",
        help="Exported function to invoke (default: main)",
    )
    parser.add_argument(
        "--ref-core",
        help=(
            "Path to the official WebAssembly spec reference interpreter binary "
            "(core), typically: <spec>/interpreter/wasm"
        ),
    )
    parser.add_argument(
        "--ref-threads",
        help=(
            "Path to the official WebAssembly threads reference interpreter "
            "binary, typically: <threads>/interpreter/wasm"
        ),
    )
    args = parser.parse_args(argv)
    if args.timeout <= 0:
        parser.error("--timeout must be greater than 0")
    return args


def main(argv: list[str]) -> int:
    args = parse_args(argv)
    modules_dir = Path(args.modules_dir)

    if not modules_dir.is_dir():
        print(f"Error: directory not found: {modules_dir}", file=sys.stderr)
        return 1

    for raw_dir in args.path_prepend:
        candidate = Path(raw_dir).expanduser().resolve()
        if not candidate.is_dir():
            print(
                f"Error: --path-prepend is not a directory: {candidate}",
                file=sys.stderr,
            )
            return 1
        os.environ["PATH"] = str(candidate) + os.pathsep + os.environ.get("PATH", "")

    reference_core = Path(args.ref_core).resolve() if args.ref_core else None
    reference_threads = (
        Path(args.ref_threads).resolve() if args.ref_threads else None
    )
    use_spec_reference = reference_core is not None or reference_threads is not None

    profiles, proposal_bits = load_runtime_profiles()
    scenario_meta = load_scenario_meta(modules_dir / "scenario_meta.csv")
    profile_filter_enabled = (
        (not args.no_profile_filter)
        and bool(profiles)
        and bool(proposal_bits)
        and bool(scenario_meta)
    )

    available_runtimes = detect_runtimes()
    if use_spec_reference:
        if len(available_runtimes) < 1:
            print(
                "Error: need at least 1 runtime in PATH for differential comparison",
                file=sys.stderr,
            )
            return 1
    else:
        if len(available_runtimes) < 2:
            print(
                "Error: need at least 2 runtimes in PATH for differential comparison",
                file=sys.stderr,
            )
            return 1

    runtime_names = [runtime.name for runtime in available_runtimes]
    reference_name = args.reference
    use_reference = (
        (not args.no_reference)
        and (not use_spec_reference)
        and reference_name in runtime_names
    )

    print(f"Detected runtimes: {', '.join(runtime_names)}", file=sys.stderr)
    if use_spec_reference and not args.no_reference:
        core_label = str(reference_core) if reference_core else "disabled"
        threads_label = str(reference_threads) if reference_threads else "disabled"
        print(f"Reference interpreter core: {core_label}", file=sys.stderr)
        print(f"Reference interpreter threads: {threads_label}", file=sys.stderr)
    elif use_reference:
        print(f"Reference runtime: {reference_name}", file=sys.stderr)
    else:
        if not args.no_reference and not use_spec_reference:
            print(
                f"Reference runtime not detected: {reference_name} (disabled)",
                file=sys.stderr,
            )
        print("Reference runtime: disabled", file=sys.stderr)

    wasm_paths = sorted(path for path in modules_dir.iterdir() if path.suffix == ".wasm")
    records: list[
        tuple[Optional[BugMetadata], Path, Optional[RunResult], dict[str, RunResult], str]
    ] = []

    for index, wasm_path in enumerate(wasm_paths, start=1):
        metadata = parse_filename(wasm_path.name)
        print(f"[{index}/{len(wasm_paths)}] Executing {wasm_path.name}", file=sys.stderr)

        reference_result: Optional[RunResult] = None
        outcomes: dict[str, RunResult] = {}

        if use_spec_reference and not args.no_reference:
            try:
                wasm_bytes = wasm_path.read_bytes()
            except OSError:
                reference_result = RunResult(Outcome.ERROR, None)
            else:
                needs_threads = module_uses_threads_feature(wasm_bytes)
                ref_path = (
                    reference_threads
                    if (needs_threads and reference_threads is not None)
                    else reference_core
                )
                if ref_path is None:
                    reference_result = RunResult(Outcome.ERROR, None)
                else:
                    reference_result = run_spec_reference(
                        ref_path, wasm_path, args.timeout, args.invoke
                    )

        per_case_meta: Optional[ScenarioMeta] = None
        if profile_filter_enabled and metadata is not None:
            per_case_meta = scenario_meta.get(metadata.case_id.zfill(6))

        for runtime in available_runtimes:
            if profile_filter_enabled and per_case_meta is not None:
                profile = profiles.get(runtime.name)
                if profile is not None and not scenario_supported_by_runtime(
                    profile, proposal_bits, per_case_meta
                ):
                    outcomes[runtime.name] = RunResult(
                        Outcome.UNSUPPORTED, 0, value=None, detail="filtered by swam_profile"
                    )
                    continue
            cmd = tuple(
                arg.replace("{file}", str(wasm_path)).replace("{invoke}", args.invoke)
                for arg in runtime.command
            )
            outcomes[runtime.name] = run_module(
                RuntimeConfig(
                    name=runtime.name,
                    command=cmd,
                    trap_patterns=runtime.trap_patterns,
                    kind=runtime.kind,
                ),
                wasm_path,
                args.timeout,
            )

        if reference_result is not None:
            verdict = classify_verdict_vs_reference_result(outcomes, reference_result)
        else:
            verdict = (
                classify_verdict_vs_reference(outcomes, reference_name)
                if use_reference
                else classify_verdict_all(outcomes)
            )

        records.append((metadata, wasm_path, reference_result, outcomes, verdict))

    headers = ["File"]
    if use_spec_reference and not args.no_reference:
        headers.append("reference")
    headers.extend(runtime_names)
    headers.append("Verdict")
    table_rows = []
    for metadata, wasm_path, reference_result, outcomes, verdict in records:
        row = [wasm_path.name]
        if use_spec_reference and not args.no_reference:
            row.append(reference_result.label if reference_result else "SKIP")
        row.extend(outcomes[name].label for name in runtime_names)
        row.append(verdict)
        table_rows.append(row)

    print("=== SWAM Offline Differential Validator ===")
    print(f"Runtimes: {', '.join(runtime_names)}")
    print(f"Modules:  {len(records)}")
    print()
    print(build_table(headers, table_rows))
    print()

    verdict_counts = {"DIVERGE": 0, "CONSISTENT": 0, "SKIP": 0}
    for _, _, _, _, verdict in records:
        verdict_counts[verdict] += 1

    print("=== Summary ===")
    print(f"DIVERGE:    {verdict_counts['DIVERGE']}")
    print(f"CONSISTENT: {verdict_counts['CONSISTENT']}")
    if verdict_counts["SKIP"]:
        print(f"SKIP:       {verdict_counts['SKIP']}")
    print(f"Total:      {len(records)}")

    if args.output:
        output_path = Path(args.output)
        write_csv(
            output_path,
            runtime_names,
            records,
            include_reference=(reference_core is not None or reference_threads is not None)
            and (not args.no_reference),
            include_details=args.include_details,
        )
        print(f"Wrote CSV results to {output_path}", file=sys.stderr)

    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
