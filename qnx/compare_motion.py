#!/usr/bin/env python3
"""Check compiled C logical-time runs against exported Python references.

The C executable reads observations, never Python actuator commands or results.
This script compares outcomes afterwards. It does not emulate QNX APIs.
"""
from __future__ import annotations

import argparse
import hashlib
import json
from pathlib import Path
import platform
import subprocess
import sys

QNX_DIR = Path(__file__).resolve().parent
ROOT = QNX_DIR.parent


def digest(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--binary", type=Path, default=QNX_DIR / "motion_replay_host")
    parser.add_argument("--tapes", type=Path, default=ROOT / "results/input-tapes")
    parser.add_argument("--output", type=Path, default=ROOT / "results/c-motion-validation.json")
    parser.add_argument("--trace-dir", type=Path)
    args = parser.parse_args()
    binary = args.binary.resolve()
    manifest_path = args.tapes / "manifest.json"
    manifest = json.loads(manifest_path.read_text())
    described = subprocess.run([str(binary), "--describe-model"], check=True,
                               capture_output=True, text=True)
    model = json.loads(described.stdout)
    errors: list[dict] = []
    contract_keys = [
        "dt_s", "duration_s", "grasp_window_mm", "pick_time_s", "recovery_check_time_s",
        "max_velocity_mps", "max_acceleration_mps2", "controller_kp",
        "observation_age_budget_ms", "prediction_horizon_budget_ms", "max_state_skew_ms",
        "pose_gap_budget_ms", "recovery_distinct_frames", "modeled_action_delay_s", "bounded_error",
    ]
    for key in contract_keys:
        if model[key] != manifest["config"][key]:
            errors.append({"kind": "model_contract", "field": key,
                           "c": model[key], "input_manifest": manifest["config"][key]})
    if model["input_rows"] != round(model["duration_s"] / model["dt_s"]) + 1:
        errors.append({"kind": "model_contract", "field": "input_rows"})

    rows = []
    input_checks = []
    if not errors:
        if args.trace_dir:
            args.trace_dir.mkdir(parents=True, exist_ok=True)
        for item in manifest["files"]:
            path = args.tapes / item["file"]
            measured_digest = digest(path)
            valid = measured_digest == item["sha256"] and item["rows"] == model["input_rows"]
            input_checks.append({"scenario": item["scenario"], "sha256": measured_digest,
                                 "matches_manifest": valid})
            if not valid:
                errors.append({"kind": "input_identity", "scenario": item["scenario"]})
                continue
            command = [str(binary), str(path.resolve()), "--scenario", item["scenario"],
                       "--seed", str(manifest["seed"])]
            if args.trace_dir:
                command.extend(["--trace", str((args.trace_dir / f"{item['scenario']}.csv").resolve())])
            result = subprocess.run(command, capture_output=True, text=True)
            if result.returncode:
                errors.append({"kind": "executable_failure", "scenario": item["scenario"],
                               "returncode": result.returncode, "stderr": result.stderr})
                continue
            parsed = [json.loads(line) for line in result.stdout.splitlines() if line.strip()]
            methods = [r["method"] for r in parsed]
            if len(methods) != 4 or set(methods) != set(manifest["config"]["methods"]):
                errors.append({"kind": "method_inventory", "scenario": item["scenario"]})
                continue
            rows.extend(parsed)

    exact_fields = ["close", "hit", "miss", "blocked", "recovered", "ready",
                    "accepted", "rejected", "false_reject", "reasons"]
    tolerance = {"pick_error_mm": 1e-8, "recovery_error_mm": 1e-8,
                 "max_command_accel_mps2": 1e-9}
    max_difference = {key: 0.0 for key in tolerance}
    reference = {(r["scenario"], r["method"]): r for r in manifest["python_reference"]}
    compared = 0
    for row in rows:
        expected = reference.get((row["scenario"], row["method"]))
        if expected is None:
            errors.append({"kind": "missing_reference", "scenario": row["scenario"],
                           "method": row["method"]})
            continue
        compared += 1
        for key in exact_fields:
            if row[key] != expected[key]:
                errors.append({"kind": "discrete_difference", "scenario": row["scenario"],
                               "method": row["method"], "field": key,
                               "c": row[key], "python": expected[key]})
        for key, allowed in tolerance.items():
            difference = abs(row[key] - expected[key])
            max_difference[key] = max(max_difference[key], difference)
            if difference > allowed:
                errors.append({"kind": "numeric_difference", "scenario": row["scenario"],
                               "method": row["method"], "field": key,
                               "c": row[key], "python": expected[key], "absolute_difference": difference})
    if compared != len(reference):
        errors.append({"kind": "incomplete_comparison", "compared": compared,
                       "expected": len(reference)})
    report = {
        "status": "passed" if not errors else "failed",
        "scope": "Independent C logical-time plant integration compared against Python reference",
        "native_qnx_ipc_executed": False,
        "scheduler_measured": False,
        "build_targets_observed": sorted({r["build_target"] for r in rows}),
        "input_seed": manifest["seed"],
        "scenario_method_cells": compared,
        "ticks_per_cell": model["input_rows"],
        "controller_steps_executed": compared * model["input_rows"],
        "stepwise_trace_compared": False,
        "exact_fields": exact_fields,
        "numeric_absolute_tolerances": tolerance,
        "maximum_absolute_differences": max_difference,
        "config_contract_matched": not any(e["kind"] == "model_contract" for e in errors),
        "c_model": model,
        "input_checks": input_checks,
        "errors": errors,
        "actual_c_summaries": rows,
        "identity": {
            "input_manifest_sha256": digest(manifest_path),
            "c_source_sha256": digest(QNX_DIR / "motion_replay.c"),
            "core_source_sha256": digest(ROOT / "src/timelens.c"),
            "binary_sha256": digest(binary),
            "note": "Content identity, not authenticity or a proof of physical correctness",
        },
        "host": {"platform": platform.platform(), "python": sys.version.split()[0]},
    }
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(report, indent=2) + "\n")
    print(json.dumps({key: report[key] for key in
                     ("status", "scenario_method_cells", "ticks_per_cell",
                      "config_contract_matched", "maximum_absolute_differences", "errors")}, indent=2))
    return 0 if not errors else 1


if __name__ == "__main__":
    raise SystemExit(main())
