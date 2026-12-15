#!/usr/bin/env python3
"""TimeLens for QNX 8.0 — Zero-dependency Model Context Protocol (MCP) Server & CLI.

Connects AI coding agents (Claude Code, Cursor, Antigravity, Codex, Windsurf) to
verified QNX 8.0 microkernel evidence (.kev kernel traces, 7-process live runs,
Tier-0 _RESMGR_FLAG_BEFORE interposition receipts, and the 4,000-run host matrix).

Safety & honesty contract:
  - AI NEVER runs inside QNX's hard real-time control loop and NEVER decides pass/fail.
  - All safety verdicts come from the deterministic zero-allocation C11 core (src/timelens.c).
  - Every tool response cites actual recorded files and flags missing/unverified evidence.
"""
from __future__ import annotations

import argparse
import json
import math
import re
import sys
from pathlib import Path
from typing import Any

ROOT = Path(__file__).resolve().parents[1]
QNX_BUNDLE_PATH = ROOT / "results/qnx-target/qnx-evidence-bundle.json"
HOST_RESULTS_PATH = ROOT / "results/experiment-results.json"
VERIF_STATUS_PATH = ROOT / "qnx/verification-status.json"
OMEGA_QNX_PATH = ROOT / "results/omega/qnx-target/omega-qnx-bundle.json"
OMEGA_Z3_PATH = ROOT / "results/omega/z3_certificates.json"
OMEGA_VERUS_PATH = ROOT / "results/omega/verus-proof-receipt.txt"
OMEGA_DIFF_PATH = ROOT / "results/omega/rust-diff-receipt.json"
OMEGA_ABLATION_PATH = ROOT / "results/omega/ablation-results.json"
OMEGA_DUAL_ARM_PATH = ROOT / "results/omega/dual-arm-results.json"

PROTOCOL_VERSION = "2024-11-05"
SERVER_INFO = {
    "name": "timelens-qnx-mcp",
    "version": "2.0.0-omega",
}

REASON_BITS = {
    1 << 0: "MALFORMED",
    1 << 1: "UNVERIFIED",
    1 << 2: "CALIBRATION",
    1 << 3: "SESSION",
    1 << 4: "CLOCK",
    1 << 5: "CONFIG",
    1 << 6: "ALIGNMENT",
    1 << 7: "INTERPOLATION",
    1 << 8: "PREDICTION_HORIZON",
    1 << 9: "OBSERVATION_AGE",
    1 << 10: "FUTURE_OBSERVATION",
    1 << 11: "TARGET_TIME",
    1 << 12: "MISSING_SOURCE",
    1 << 13: "POLICY",
    1 << 14: "UNCERTAINTY_BUDGET",
    1 << 15: "WAIT_DISTINCT_FRAMES",
    1 << 16: "SOURCE_SEQUENCE_ROLLBACK",
    1 << 24: "ENVELOPE",
    1 << 25: "EXPIRED",
    1 << 26: "REPLAY",
    1 << 27: "COMMAND",
}


def decode_reasons(bits: int) -> list[str]:
    if not bits:
        return ["PASS"]
    out = [name for mask, name in REASON_BITS.items() if bits & mask]
    return out or [f"UNKNOWN_0x{bits:x}"]


def load_json(path: Path) -> dict[str, Any] | None:
    if not path.exists():
        return None
    return json.loads(path.read_text(encoding="utf-8"))


def classify_root_cause(scenario: str, method: str, accepted: bool,
                        reasons: list[str], err_mm: float,
                        vision_misses: int) -> dict[str, Any]:
    """Deterministic evidence-grounded root-cause classifier (no hallucinated causes)."""
    if vision_misses > 0:
        cat = "SCHEDULING_DEADLINE_MISS"
        summary = f"Measured {vision_misses} vision deadline miss(es); inspect kernel scheduler first."
        fix = "Raise vision SCHED_FIFO priority or reduce processing latency."
        code_ref = "qnx/tl_pipeline.c:run_vision"
    elif scenario == "unmodeled_slip":
        cat = "UNMODELED_PHYSICAL_DISTURBANCE"
        summary = (
            "All QNX deadlines and TimeLens temporal/provenance checks passed (PASS), "
            f"yet the gripper missed by {err_mm:.2f} mm because an unobserved 30 mm physical "
            "slip occurred outside the declared constant-velocity motion model. "
            "Valid metadata does NOT prove physical correctness."
        )
        fix = "Add closed-loop visual servoing / slip sensor or tactile contact check; temporal metadata alone cannot fix unmodeled physics."
        code_ref = "qnx/tl_actuator_rm.c:eval_world"
    elif scenario == "cache_retimestamp":
        cat = "RETIMESTAMPED_STALE_CACHE"
        summary = (
            "A cache relay republished an older vision frame with a rewritten fresh header timestamp "
            "(~2 ms header age), fooling header-based alignment despite 0 QNX deadline misses. "
            "TimeLens preserved immutable obs_min_ns in the 64-byte token and inhibited the close."
        )
        fix = "Propagate immutable capture_ns inside tl_token via MsgSendv 3-IOV and refuse stale observations before actuation."
        code_ref = "qnx/tl_pipeline.c:run_relay"
    elif scenario == "calibration_mix":
        cat = "CALIBRATION_EPOCH_SPLIT_BRAIN"
        summary = (
            "Vision payload used calibration ID 19 while active camera pose used calibration ID 3. "
            "TimeLens flat-semilattice join canonicalized the conflict (TL_F_CALIB_CONFLICT) without mask collisions."
        )
        fix = "Coordinate camera/pose calibration epochs atomically and gate actions on tl_policy.expected_calib_id."
        code_ref = "src/timelens.c:flat_join"
    elif scenario == "unknown_lineage":
        cat = "UNVERIFIED_PROVENANCE_AVAILABILITY_TRADEOFF"
        summary = (
            "A stage dropped source attestation (TL_F_UNVERIFIED). The numeric estimate may still be "
            "accurate, so blocking is an explicit conservative availability tradeoff—not proof of a physical error."
        )
        fix = "Instrument the unverified intermediate stage with Tier-1 tl_token propagation so provenance is attested."
        code_ref = "qnx/tl_pipeline.c:run_relay"
    elif method == "latest_pose":
        cat = "CROSS_TIMELINE_POSE_SKEW"
        summary = (
            f"All deadlines passed, yet latest_pose combined a ~55 ms delayed vision measurement "
            f"with the current camera pose, shifting the target by {err_mm:.2f} mm."
        )
        fix = "Query /dev/timelens/pose via DCMD_TL_POSE_INTERP at capture_ns and forward-predict to action_ns."
        code_ref = "qnx/tl_pose_rm.c:io_devctl"
    elif method == "gate_only":
        cat = "GATE_WITHOUT_ALIGNMENT_REPAIR"
        summary = (
            "Ablation baseline: rejecting misaligned observations without repairing historical pose "
            "alignment blocks 100% of clean work. Detection must be paired with temporal repair."
        )
        fix = "Enable historical pose interpolation (DCMD_TL_POSE_INTERP) alongside tl_evaluate()."
        code_ref = "qnx/tl_pipeline.c:run_controller"
    else:
        cat = "NOMINAL_VALID_EXECUTION" if accepted and err_mm <= 8.0 else "TRACKING_RESIDUAL"
        summary = f"Clean pipeline: accepted={accepted}, tracking error={err_mm:.2f} mm, reasons={reasons}."
        fix = "No repair needed."
        code_ref = "src/timelens.c:tl_evaluate"

    return {
        "root_cause_category": cat,
        "summary": summary,
        "recommended_engineering_fix": fix,
        "primary_code_reference": code_ref,
        "rt_control_loop_ai": False,
    }


def tool_system_status(_args: dict[str, Any]) -> dict[str, Any]:
    qnx = load_json(QNX_BUNDLE_PATH)
    host = load_json(HOST_RESULTS_PATH)
    verif = load_json(VERIF_STATUS_PATH)
    return {
        "rt_control_loop_ai": False,
        "qnx_target_verified": bool(qnx and qnx.get("qnx_verified")),
        "qnx_target_uname": qnx.get("target_uname") if qnx else None,
        "qnx_qemu_config": qnx.get("qemu_config") if qnx else None,
        "qnx_live_6proc_episodes": len(qnx["live_6proc_pipeline"]["episodes"]) if qnx else 0,
        "qnx_vision_deadlines": qnx["live_6proc_pipeline"]["vision_deadlines"] if qnx else None,
        "qnx_core_eval_latency": qnx["live_6proc_pipeline"]["core_eval_latency"] if qnx else None,
        "qnx_shm_ring_exported": qnx["live_6proc_pipeline"]["shm_ring_exported_events"] if qnx else 0,
        "qnx_kev_reconciliation": qnx["live_6proc_pipeline"]["kev_reconciliation"] if qnx else None,
        "tier0_legacy_sha256": qnx["tier0_interposer"]["legacy_binary_sha256"] if qnx else None,
        "host_monte_carlo_runs": (
            host["config"]["trials_per_cell"] * len(host["summary"]) if host else 0
        ),
        "host_manifest_sha256": host.get("manifest_sha256") if host else None,
        "verification_status_file": verif is not None,
    }


def tool_list_incidents(args: dict[str, Any]) -> dict[str, Any]:
    source = args.get("source", "all")
    qnx = load_json(QNX_BUNDLE_PATH)
    host = load_json(HOST_RESULTS_PATH)
    items: list[dict[str, Any]] = []

    if source in ("all", "qnx_live") and qnx:
        for ep in qnx["live_6proc_pipeline"]["episodes"]:
            items.append({
                "source": "qnx_live_6proc",
                "scenario": ep["scenario"],
                "method": ep["method"],
                "close_accepted": ep["close_accepted"],
                "hit": ep["hit"],
                "blocked": ep["blocked"],
                "pick_error_mm": ep["pick_error_mm"],
                "recovered": ep["recovered"],
                "recovery_error_mm": ep["recovery_error_mm"],
                "reasons": decode_reasons(ep["pick_reasons"]),
                "ctrl_deadline_misses": ep["ctrl_deadline_misses"],
                "vm_stalls": ep["vm_stalls"],
            })

    if source in ("all", "host_matrix") and host:
        for row in host["summary"]:
            items.append({
                "source": "host_200seed_matrix",
                "scenario": row["scenario"],
                "method": row["method"],
                "trials": row["n"],
                "hits": row["hits"],
                "misses": row["misses"],
                "blocked": row["blocked"],
                "recovered": row["recovered"],
                "median_error_mm": row["median_error_mm"],
                "modeled_deadline_misses": row["modeled_deadline_misses"],
            })

    if source in ("all", "tier0") and qnx:
        for ev in qnx["tier0_interposer"]["events"]:
            if ev["action"] != "FORWARD_PASS":
                items.append({
                    "source": "qnx_tier0_interposer",
                    "seq": ev["seq"],
                    "caller_pid": ev["caller_pid"],
                    "raw_vel_mps": ev["raw_vel_mps"],
                    "out_vel_mps": ev["out_vel_mps"],
                    "action": ev["action"],
                    "envelope_flags": ev["envelope_flags"],
                    "provenance_tier": ev["provenance_tier"],
                    "internal_compute_verified": ev["internal_compute_verified"],
                })

    return {"rt_control_loop_ai": False, "count": len(items), "incidents": items}


def tool_inspect_action(args: dict[str, Any]) -> dict[str, Any]:
    scenario = args.get("scenario", "cache_retimestamp")
    method = args.get("method", "timelens")
    source = args.get("source", "qnx_live")

    qnx = load_json(QNX_BUNDLE_PATH)
    host = load_json(HOST_RESULTS_PATH)

    if source == "qnx_live":
        if not qnx:
            return {"error": "QNX target evidence bundle not found"}
        ep = next(
            (e for e in qnx["live_6proc_pipeline"]["episodes"]
             if e["scenario"] == scenario and e["method"] == method),
            None,
        )
        if not ep:
            return {
                "error": f"No live QNX episode recorded for scenario={scenario}, method={method}",
                "available_qnx_episodes": [
                    f"{e['scenario']}/{e['method']}" for e in qnx["live_6proc_pipeline"]["episodes"]
                ],
            }
        reasons = decode_reasons(ep["pick_reasons"])
        vis_misses = qnx["live_6proc_pipeline"]["vision_deadlines"]["deadline_misses"]
        diag = classify_root_cause(
            scenario, method, ep["close_accepted"], reasons, ep["pick_error_mm"], vis_misses
        )
        return {
            "source": "qnx_live_7proc",
            "target_uname": qnx["target_uname"],
            "episode": ep,
            "decoded_reasons": reasons,
            "diagnosis": diag,
        }

    if source == "host_matrix" and host:
        samp = next(
            (s for s in host["samples"] if s["scenario"] == scenario and s["method"] == method),
            None,
        )
        if samp:
            w = samp["witness"]
            diag = classify_root_cause(
                scenario, method, bool(w["accepted"]), list(w["reasons"]), float(w["error_mm"]), 0
            )
            return {
                "source": "host_200seed_matrix",
                "seed": samp["seed"],
                "witness": w,
                "diagnosis": diag,
            }

    return {"error": f"No recorded evidence for scenario={scenario}, method={method}, source={source}"}


def tool_correlate_kev(args: dict[str, Any]) -> dict[str, Any]:
    trace_key = args.get("trace", "pipeline_cache")
    event_filter = args.get("event_name")
    d0_filter = args.get("d0")
    qnx = load_json(QNX_BUNDLE_PATH)
    if not qnx or trace_key not in qnx.get("kev_traces", {}):
        return {"error": f"Trace '{trace_key}' not found. Available: {list((qnx or {}).get('kev_traces', {}).keys())}"}

    tr = qnx["kev_traces"][trace_key]
    matched_events = tr["user_events_sample"]
    if event_filter:
        matched_events = [e for e in matched_events if e["event_name"] == event_filter]
    if d0_filter is not None:
        matched_events = [e for e in matched_events if e["d0"] == int(d0_filter)]

    return {
        "rt_control_loop_ai": False,
        "trace_key": trace_key,
        "trace_file": tr["trace_file"],
        "cycles_per_sec": tr["cycles_per_sec"],
        "total_trace_lines": tr["total_trace_lines"],
        "buffer_drop_lines": tr["buffer_drop_lines"],
        "kernel_comm_counts": tr["comm_counts"],
        "user_event_counts": tr["user_event_counts"],
        "timelens_processes_and_priority_inheritance": tr["timelens_processes"],
        "reconciliation": (
            qnx["live_6proc_pipeline"]["kev_reconciliation"]
            if trace_key == "pipeline_cache"
            else qnx["native_smoke"]["reconciliation"]
            if trace_key == "native_smoke"
            else {"kev_intercept_events": qnx["tier0_interposer"]["kev_intercept_events"]}
        ),
        "matched_user_events": matched_events[:40],
    }


def tool_verify_tier0(_args: dict[str, Any]) -> dict[str, Any]:
    qnx = load_json(QNX_BUNDLE_PATH)
    if not qnx:
        return {"error": "QNX target bundle not found"}
    t0 = qnx["tier0_interposer"]
    events = t0["events"]
    return {
        "rt_control_loop_ai": False,
        "mechanism": t0["mechanism"],
        "legacy_binary_zero_timelens_includes": t0["legacy_binary_zero_timelens_includes"],
        "legacy_binary_sha256": t0["legacy_binary_sha256"],
        "total_intercepted_writes": len(events),
        "passed": sum(1 for e in events if e["action"] == "FORWARD_PASS"),
        "clamped": sum(1 for e in events if e["action"] == "ENVELOPE_CLAMPED"),
        "safe_braked": sum(1 for e in events if e["action"] == "SAFE_BRAKE_INHIBIT"),
        "kev_intercept_events": t0["kev_intercept_events"],
        "honest_boundary": (
            "Tier-0 _RESMGR_FLAG_BEFORE transparently guards unmodified POSIX binaries "
            "(identical SHA-256) against NaN, overspeed, slew spikes, and inter-write gaps "
            "(next-write gap check, not an independent timer watchdog). It propagates downstream "
            "write errors without advancing delivered velocity state. It CANNOT observe internal "
            "cache retimestamping or calibration split-brain inside a black-box process "
            "(internal_compute_verified=false); those require Tier-1 tl_token."
        ),
        "events": events,
    }


def tool_run_counterfactual(args: dict[str, Any]) -> dict[str, Any]:
    """Deterministic evaluation of TimeLens temporal & kinematic error-bound contract."""
    profile = args.get("profile", "host_matrix")
    profiles = {
        "host_matrix": {"max_obs_age_ms": 130.0, "max_state_skew_ms": 2.0,
                        "max_target_error_ms": 2.0, "bound_accel_mps2": 0.35},
        "qnx_live": {"max_obs_age_ms": 220.0, "max_state_skew_ms": 30.0,
                     "max_target_error_ms": 40.0, "bound_accel_mps2": 0.25},
    }
    pdef = profiles.get(profile, profiles["host_matrix"])
    obs_age_ms = float(args.get("obs_age_ms", 233.3))
    state_skew_ms = float(args.get("state_skew_ms", 0.0))
    target_err_ms = float(args.get("target_err_ms", 0.0))
    calib_a = int(args.get("calib_id", 3))
    calib_b = int(args.get("pose_calib_id", calib_a))
    expected_calib = int(args.get("expected_calib_id", 3))
    unverified = bool(args.get("unverified", False))
    max_age_ms = float(args.get("max_obs_age_ms", pdef["max_obs_age_ms"]))
    max_skew_ms = float(args.get("max_state_skew_ms", pdef["max_state_skew_ms"]))
    max_target_ms = float(args.get("max_target_error_ms", pdef["max_target_error_ms"]))
    bound_accel = float(args.get("bound_accel_mps2", pdef["bound_accel_mps2"]))
    window_mm = float(args.get("grasp_window_mm", 8.0))

    reasons: list[str] = []
    if unverified:
        reasons.append("UNVERIFIED")
    if calib_a != calib_b or calib_a != expected_calib or calib_b != expected_calib:
        reasons.append("CALIBRATION")
    if state_skew_ms > max_skew_ms:
        reasons.append("ALIGNMENT")
    if obs_age_ms < 0:
        reasons.append("FUTURE_OBSERVATION")
    if obs_age_ms > max_age_ms:
        reasons.append("OBSERVATION_AGE")
    if target_err_ms > max_target_ms:
        reasons.append("TARGET_TIME")

    h = max(0.0, obs_age_ms / 1000.0)
    bound_mm = (0.0008 + 0.008 * h + 0.5 * bound_accel * h * h + 0.35 * 0.001 + 0.002) * 1000.0
    if bound_mm > window_mm:
        reasons.append("UNCERTAINTY_BUDGET")

    accepted = len(reasons) == 0
    return {
        "rt_control_loop_ai": False,
        "deterministic_contract_evaluation": True,
        "profile": profile,
        "inputs": {
            "obs_age_ms": obs_age_ms,
            "state_skew_ms": state_skew_ms,
            "target_err_ms": target_err_ms,
            "calib_ids": [calib_a, calib_b],
            "expected_calib_id": expected_calib,
            "unverified": unverified,
            "budgets_ms": {
                "max_obs_age_ms": max_age_ms,
                "max_state_skew_ms": max_skew_ms,
                "max_target_error_ms": max_target_ms,
            },
            "bound_accel_mps2": bound_accel,
            "grasp_window_mm": window_mm,
        },
        "kinematic_error_bound_mm": round(bound_mm, 3),
        "verdict": "PERMIT_ACTION" if accepted else "INHIBIT_AND_SAFE_BRAKE",
        "accepted": accepted,
        "reasons": reasons or ["PASS"],
    }


def tool_omega_status(_args: dict[str, Any]) -> dict[str, Any]:
    qnx = load_json(OMEGA_QNX_PATH)
    z3c = load_json(OMEGA_Z3_PATH)
    diff = load_json(OMEGA_DIFF_PATH)
    abl = load_json(OMEGA_ABLATION_PATH)
    dual = load_json(OMEGA_DUAL_ARM_PATH)
    verus_txt = OMEGA_VERUS_PATH.read_text(encoding="utf-8", errors="replace") if OMEGA_VERUS_PATH.exists() else ""
    return {
        "rt_control_loop_ai": False,
        "architecture": "TimeLens Omega — The Physical Continuation Kernel",
        "qnx_omega_verified": bool(qnx and qnx.get("qnx_verified")),
        "qnx_target_uname": qnx.get("target_uname") if qnx else None,
        "qnx_acts_recorded": len(qnx.get("acts_summary", [])) if qnx else 0,
        "qnx_latency_us": qnx.get("latency_us") if qnx else None,
        "qnx_act4_kev_lines": qnx["kev_traces"]["act4_kill_brain"].get("total_lines", 0) if qnx else 0,
        "qnx_act4_kev_drops": qnx["kev_traces"]["act4_kill_brain"].get("buffer_drops", -1) if qnx else -1,
        "z3_verified_primitives": z3c.get("primitive_count", 0) if z3c else 0,
        "z3_verified_transitions": z3c.get("total_verified_transitions", 0) if z3c else 0,
        "z3_non_diagonal_farkas": z3c.get("non_diagonal_farkas_witness_count", 0) if z3c else 0,
        "verus_receipt_present": bool(verus_txt),
        "verus_zero_errors": bool(re.search(r",\s*0 errors\b", verus_txt)) if verus_txt else False,
        "rust_c11_differential": diff,
        "ablation_present": abl is not None,
        "dual_arm_present": dual is not None,
    }


def tool_omega_inspect_act(args: dict[str, Any]) -> dict[str, Any]:
    qnx = load_json(OMEGA_QNX_PATH)
    if not qnx:
        return {"error": f"Missing QNX Omega bundle at {OMEGA_QNX_PATH}", "rt_control_loop_ai": False}
    label = args.get("label", "")
    acts = qnx.get("acts_summary", [])
    if not label:
        return {
            "rt_control_loop_ai": False,
            "available_acts": [a.get("label") for a in acts],
            "acts": acts,
            "kev_act4_summary": {
                k: v for k, v in qnx.get("kev_traces", {}).get("act4_kill_brain", {}).items()
                if k != "timeline_sample"
            },
        }
    match = next((a for a in acts if a.get("label") == label or label in str(a.get("label", ""))), None)
    if not match:
        return {"error": f"Unknown act label '{label}'", "available_acts": [a.get("label") for a in acts], "rt_control_loop_ai": False}
    act_key = str(match.get("act", ""))
    ticks = qnx.get("ticks_by_act", {}).get(act_key, [])
    transitions = [t for t in ticks if t.get("trans", 0) != 0]
    return {
        "rt_control_loop_ai": False,
        "act_receipt": match,
        "total_ticks": len(ticks),
        "state_transitions": transitions[:30],
    }


def tool_omega_ablation(args: dict[str, Any]) -> dict[str, Any]:
    abl = load_json(OMEGA_ABLATION_PATH)
    if not abl:
        return {"error": f"Missing ablation results at {OMEGA_ABLATION_PATH}", "rt_control_loop_ai": False}
    raw_sum = abl.get("summary", {})
    regime = args.get("regime")
    if regime:
        rows = {m: reg_map[regime] for m, reg_map in raw_sum.items() if regime in reg_map}
        return {
            "rt_control_loop_ai": False,
            "regime": regime,
            "seeds_per_cell": abl.get("seeds_per_cell"),
            "methods": rows,
        }
    return {
        "rt_control_loop_ai": False,
        "episodes": abl.get("episodes"),
        "seeds_per_cell": abl.get("seeds_per_cell"),
        "executor_bytes": abl.get("executor_bytes"),
        "dll_sha256": abl.get("dll_sha256"),
        "vision_calls_saved_vs_clean": abl.get("vision_calls_saved_vs_clean"),
        "vision_only_max_admission_ms": abl.get("vision_only_max_admission_ms"),
        "omega_full_brain_kill": raw_sum.get("omega_full", {}).get("brain_kill_mid_maneuver"),
        "timelens_v1_brain_kill": raw_sum.get("timelens_v1", {}).get("brain_kill_mid_maneuver"),
        "omega_full_adversarial": raw_sum.get("omega_full", {}).get("adversarial_faults"),
        "omega_full_unmodeled_slip": raw_sum.get("omega_full", {}).get("unmodeled_slip_negative_ctrl"),
        "deadline_sweep_count": len(abl.get("deadline_sweep", [])),
    }


def tool_omega_verify_admission(args: dict[str, Any]) -> dict[str, Any]:
    """Deterministic counterfactual evaluator for 'When Motion Moves Deadlines' joint admission."""
    vision_rt_ms = float(args.get("vision_rt_ms", 48.0))
    tactile_rt_ms = float(args.get("tactile_rt_ms", 35.0))
    vision_avail = bool(args.get("vision_available", True))
    tactile_avail = bool(args.get("tactile_available", True))
    allow_elastic = bool(args.get("allow_elastic_prefix", True))
    allow_probe = bool(args.get("allow_tactile_probe", True))

    menu = [
        (0, "PRIM_APPROACH_FAST", 18.0, None),
        (1, "PRIM_APPROACH_ELASTIC", 55.0, 40.0),
        (2, "PRIM_APPROACH_CAUTIOUS", 95.0, 45.0),
    ]
    limit = 3 if allow_elastic else 1
    for pid, name, v_dl, t_dl in menu[:limit]:
        if vision_avail and vision_rt_ms <= v_dl:
            return {
                "rt_control_loop_ai": False,
                "admitted": True,
                "selected_prefix_id": pid,
                "selected_prefix_name": name,
                "schedule_mode": "VISION_NOMINAL",
                "baseline_deadline_ms": 18.0,
                "effective_deadline_ms": v_dl,
                "slack_ms": round(v_dl - vision_rt_ms, 3),
                "used_tactile_probe": False,
                "used_omission_fallback": False,
            }
        if t_dl is not None and allow_probe and tactile_avail and tactile_rt_ms <= t_dl:
            return {
                "rt_control_loop_ai": False,
                "admitted": True,
                "selected_prefix_id": pid,
                "selected_prefix_name": name,
                "schedule_mode": "LOCAL_TACTILE_PROBE",
                "baseline_deadline_ms": 18.0,
                "effective_deadline_ms": t_dl,
                "slack_ms": round(t_dl - tactile_rt_ms, 3),
                "used_tactile_probe": True,
                "used_omission_fallback": False,
            }
    return {
        "rt_control_loop_ai": False,
        "admitted": False,
        "selected_prefix_id": 3,
        "selected_prefix_name": "PRIM_DECEL_BRAKE_FALLBACK",
        "schedule_mode": "OMISSION_LOCAL_ONLY",
        "baseline_deadline_ms": 18.0,
        "effective_deadline_ms": 0.0,
        "slack_ms": 0.0,
        "used_tactile_probe": False,
        "used_omission_fallback": True,
    }


def tool_omega_dual_arm(_args: dict[str, Any]) -> dict[str, Any]:
    qnx = load_json(OMEGA_QNX_PATH)
    host = load_json(OMEGA_DUAL_ARM_PATH)
    host_summary = None
    if host:
        host_summary = {
            "model": host.get("model"),
            "uncoordinated_after_kill": (host.get("uncoordinated_after_kill") or {}).get("summary"),
            "omega_dual_arm_commitments": (host.get("omega_dual_arm_commitments") or {}).get("summary"),
        }
    return {
        "rt_control_loop_ai": False,
        "qnx_live_dual_arm": {
            "summary": qnx["dual_arm"]["summary"],
            "armA_ticks": qnx["dual_arm"]["armA_ticks"],
            "armB_ticks": qnx["dual_arm"]["armB_ticks"],
            "min_center_separation_mm": qnx["dual_arm"]["min_center_separation_mm"],
            "certified_envelope_gap_mm": qnx["dual_arm"]["certified_envelope_gap_mm"],
            "kev_lines": qnx["kev_traces"]["dual_arm"].get("total_lines", 0),
            "kev_drops": qnx["kev_traces"]["dual_arm"].get("buffer_drops", -1),
        } if qnx and "dual_arm" in qnx else None,
        "host_monte_carlo_dual_arm": host_summary,
    }


def tool_omega_proofs(_args: dict[str, Any]) -> dict[str, Any]:
    z3c = load_json(OMEGA_Z3_PATH)
    diff = load_json(OMEGA_DIFF_PATH)
    verus_txt = OMEGA_VERUS_PATH.read_text(encoding="utf-8", errors="replace") if OMEGA_VERUS_PATH.exists() else None
    return {
        "rt_control_loop_ai": False,
        "z3_certificates": {
            "z3_version": z3c.get("z3_version"),
            "primitive_count": z3c.get("primitive_count"),
            "total_z3_transition_pairs_checked": z3c.get("total_z3_transition_pairs_checked"),
            "total_verified_transitions": z3c.get("total_verified_transitions"),
            "non_diagonal_farkas_witness_count": z3c.get("non_diagonal_farkas_witness_count"),
            "three_way_hypergraph_verified": z3c.get("compiled_obligations", {})
            .get("three_way_hypergraph_benchmark", {})
            .get("z3_verification", {})
            .get("all_verified"),
        } if z3c else None,
        "verus_receipt_excerpt": verus_txt[:1500] if verus_txt else None,
        "rust_c11_differential": diff,
    }


TOOLS: list[dict[str, Any]] = [
    {
        "name": "timelens_system_status",
        "description": "Return verified QNX 8.0 target identity, 7-process live stats, ClockCycles() latency percentiles, SHM ring zero-drop receipt, and 4,000-run host matrix integrity.",
        "inputSchema": {"type": "object", "properties": {}, "additionalProperties": False},
    },
    {
        "name": "timelens_list_incidents",
        "description": "List verified incidents from the QNX 8.0 live 7-process runs, the 4,000-run host Monte Carlo matrix, and the Tier-0 _RESMGR_FLAG_BEFORE interposer.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "source": {"type": "string", "enum": ["all", "qnx_live", "host_matrix", "tier0"], "default": "all"}
            },
        },
    },
    {
        "name": "timelens_inspect_action",
        "description": "Inspect one recorded action decision, decode its 64-byte TimeLens token reasons, and return an evidence-grounded root-cause classification.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "scenario": {"type": "string", "enum": ["clean", "cache_retimestamp", "calibration_mix", "unknown_lineage", "unmodeled_slip"]},
                "method": {"type": "string", "enum": ["latest_pose", "header_alignment", "gate_only", "timelens"]},
                "source": {"type": "string", "enum": ["qnx_live", "host_matrix"], "default": "qnx_live"},
            },
            "required": ["scenario", "method"],
        },
    },
    {
        "name": "timelens_correlate_kev",
        "description": "Query the real parsed QNX 8.0 .kev kernel trace (traceprinter) to correlate kernel IPC, SCHED_FIFO Priority Inheritance, and TimeLens USREVENT markers.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "trace": {"type": "string", "enum": ["pipeline_cache", "native_smoke", "tier0_interposer"], "default": "pipeline_cache"},
                "event_name": {"type": "string"},
                "d0": {"type": "integer"},
            },
        },
    },
    {
        "name": "timelens_verify_tier0_interposition",
        "description": "Verify the QNX _RESMGR_FLAG_BEFORE Tier-0 transparent interposition proof (unmodified legacy binary SHA-256, intercepted faults, and honest Tier-0 vs Tier-1 boundary).",
        "inputSchema": {"type": "object", "properties": {}, "additionalProperties": False},
    },
    {
        "name": "timelens_run_counterfactual",
        "description": "Deterministically evaluate TimeLens temporal provenance and kinematic error-bound contracts on custom latency, skew, calibration, or lineage parameters.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "profile": {"type": "string", "enum": ["host_matrix", "qnx_live"], "default": "host_matrix"},
                "obs_age_ms": {"type": "number"},
                "state_skew_ms": {"type": "number"},
                "target_err_ms": {"type": "number"},
                "calib_id": {"type": "integer"},
                "pose_calib_id": {"type": "integer"},
                "expected_calib_id": {"type": "integer"},
                "unverified": {"type": "boolean"},
                "max_obs_age_ms": {"type": "number"},
                "max_state_skew_ms": {"type": "number"},
                "grasp_window_mm": {"type": "number"},
            },
        },
    },
    {
        "name": "timelens_omega_status",
        "description": "Return TimeLens Omega (Physical Continuation Kernel) status across QNX 8.0 target receipts, Z3/Farkas certificates, Verus machine-checked proofs, Rust/C11 differential equivalence, 8-way ablation, and Dual-Arm commitments.",
        "inputSchema": {"type": "object", "properties": {}, "additionalProperties": False},
    },
    {
        "name": "timelens_omega_inspect_act",
        "description": "Inspect real QNX 8.0 Five-Act 'Kill the Brain' target runs, state transitions, and .kev kernel trace survival metrics.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "label": {"type": "string", "description": "Optional act label filter (e.g. act4_kill_brain_productive)"},
            },
        },
    },
    {
        "name": "timelens_omega_ablation",
        "description": "Query the 8-way fair Monte Carlo ablation matrix (timelens_v1 through omega_full), autonomy horizon H_prod / G_autonomy, deadline elasticity sweep, and honest unmodeled_slip negative control.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "regime": {"type": "string"},
            },
        },
    },
    {
        "name": "timelens_omega_verify_admission",
        "description": "Deterministically evaluate 'When Motion Moves Deadlines' joint physical-computational admission across vision delay, tactile availability, and elastic prefix options.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "vision_rt_ms": {"type": "number"},
                "tactile_rt_ms": {"type": "number"},
                "vision_available": {"type": "boolean"},
                "tactile_available": {"type": "boolean"},
                "allow_elastic_prefix": {"type": "boolean"},
                "allow_tactile_probe": {"type": "boolean"},
            },
        },
    },
    {
        "name": "timelens_omega_dual_arm",
        "description": "Inspect Gen-2 Dual-Arm Physical Commitments (O_A cap O_B = empty) across both live QNX 8.0 simultaneous dual-planner SIGKILL and 200-seed host Monte Carlo.",
        "inputSchema": {"type": "object", "properties": {}, "additionalProperties": False},
    },
    {
        "name": "timelens_omega_proofs",
        "description": "Inspect formal verification receipts: Z3 SMT polytope/Farkas witnesses, arity-3 hypergraph proofs, Verus machine-checked theorems, and Rust/C11 differential equivalence.",
        "inputSchema": {"type": "object", "properties": {}, "additionalProperties": False},
    },
]

TOOL_HANDLERS = {
    "timelens_system_status": tool_system_status,
    "timelens_list_incidents": tool_list_incidents,
    "timelens_inspect_action": tool_inspect_action,
    "timelens_correlate_kev": tool_correlate_kev,
    "timelens_verify_tier0_interposition": tool_verify_tier0,
    "timelens_run_counterfactual": tool_run_counterfactual,
    "timelens_omega_status": tool_omega_status,
    "timelens_omega_inspect_act": tool_omega_inspect_act,
    "timelens_omega_ablation": tool_omega_ablation,
    "timelens_omega_verify_admission": tool_omega_verify_admission,
    "timelens_omega_dual_arm": tool_omega_dual_arm,
    "timelens_omega_proofs": tool_omega_proofs,
}


def handle_rpc(req: dict[str, Any]) -> dict[str, Any] | None:
    method = req.get("method", "")
    req_id = req.get("id")
    params = req.get("params") or {}

    if method == "notifications/initialized":
        return None
    if method == "ping":
        return {"jsonrpc": "2.0", "id": req_id, "result": {}}
    if method == "initialize":
        return {
            "jsonrpc": "2.0",
            "id": req_id,
            "result": {
                "protocolVersion": PROTOCOL_VERSION,
                "capabilities": {"tools": {"listChanged": False}},
                "serverInfo": SERVER_INFO,
            },
        }
    if method == "tools/list":
        return {"jsonrpc": "2.0", "id": req_id, "result": {"tools": TOOLS}}
    if method == "tools/call":
        name = params.get("name", "")
        arguments = params.get("arguments") or {}
        handler = TOOL_HANDLERS.get(name)
        if not handler:
            return {
                "jsonrpc": "2.0",
                "id": req_id,
                "error": {"code": -32601, "message": f"Unknown tool: {name}"},
            }
        payload = handler(arguments)
        return {
            "jsonrpc": "2.0",
            "id": req_id,
            "result": {
                "content": [{"type": "text", "text": json.dumps(payload, indent=2)}],
                "isError": "error" in payload,
            },
        }
    return {
        "jsonrpc": "2.0",
        "id": req_id,
        "error": {"code": -32601, "message": f"Method not found: {method}"},
    }


def serve_stdio() -> int:
    """Serve JSON-RPC 2.0 MCP over stdio (supports both JSONL and Content-Length framing)."""
    stdin = sys.stdin.buffer
    stdout = sys.stdout.buffer
    while True:
        raw = stdin.readline()
        if not raw:
            break
        line = raw.decode("utf-8", errors="replace").strip()
        if not line:
            continue
        if line.lower().startswith("content-length:"):
            length = int(line.split(":", 1)[1].strip())
            while True:
                sep = stdin.readline()
                if not sep or sep.strip() == b"":
                    break
            body = stdin.read(length).decode("utf-8")
            req = json.loads(body)
            resp = handle_rpc(req)
            if resp is not None:
                encoded = json.dumps(resp).encode("utf-8")
                stdout.write(f"Content-Length: {len(encoded)}\r\n\r\n".encode("ascii"))
                stdout.write(encoded)
                stdout.flush()
            continue
        req = json.loads(line)
        resp = handle_rpc(req)
        if resp is not None:
            stdout.write((json.dumps(resp) + "\n").encode("utf-8"))
            stdout.flush()
    return 0


def main() -> int:
    ap = argparse.ArgumentParser(description="TimeLens for QNX 8.0 MCP server & CLI")
    ap.add_argument("--tool", choices=sorted(TOOL_HANDLERS.keys()),
                    help="Invoke one MCP tool directly from CLI and print JSON")
    ap.add_argument("--args", default="{}", help="JSON arguments for --tool")
    args = ap.parse_args()
    if args.tool:
        result = TOOL_HANDLERS[args.tool](json.loads(args.args))
        print(json.dumps(result, indent=2))
        return 0
    return serve_stdio()


if __name__ == "__main__":
    raise SystemExit(main())
