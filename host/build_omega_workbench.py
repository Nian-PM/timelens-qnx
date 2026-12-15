#!/usr/bin/env python3
"""Build the self-contained offline TimeLens Omega Future-Branch-Tree Workbench.

Bundles ALL real verified TimeLens Omega receipts into `host/workbench_omega.html`
with zero network/CDN dependencies, strictly separating:
  - Formal proofs (Z3 SMT + Farkas witnesses, Verus 48/0, Rust<->C11 differential)
  - Real QNX 8.0 target receipts (Five-Act "Kill the Brain", Dual-Arm kill, .kev traces)
  - Host Monte Carlo experiments (8-way 11,200-run ablation + 200-seed Dual-Arm)

Preserves TimeLens v1's `host/workbench.html` completely untouched.
"""
from __future__ import annotations

import argparse
import json
from pathlib import Path
from typing import Any

ROOT = Path(__file__).resolve().parents[1]
OMEGA_RES = ROOT / "results" / "omega"


def safe_json_embed(obj: Any) -> str:
    payload = json.dumps(obj, ensure_ascii=False, separators=(",", ":"), allow_nan=False)
    return payload.replace("<", "\\u003c").replace("\u2028", "\\u2028").replace("\u2029", "\\u2029")


def load_json_opt(path: Path) -> Any:
    if not path.exists():
        return None
    return json.loads(path.read_text(encoding="utf-8"))


def normalize_ablation(raw: dict[str, Any]) -> dict[str, Any]:
    if not raw or "summary" not in raw:
        return {}
    seeds = int(raw.get("seeds_per_cell", 200))
    rows: list[dict[str, Any]] = []
    raw_sum = raw["summary"]
    for method, reg_map in raw_sum.items():
        for regime, m in reg_map.items():
            ins = max(1, int(m.get("insertable", seeds)))
            comp = int(m.get("completed", 0))
            viol = int(m.get("violated", 0))
            h_obj = m.get("H_prod_ms") or {}
            rows.append({
                "method": method,
                "regime": regime,
                "insertable": ins,
                "completed": comp,
                "obstruction_hold": int(m.get("obstruction_hold", 0)),
                "completion_rate_pct": round(100.0 * comp / ins, 2),
                "violation_rate_pct": round(100.0 * viol / seeds, 2),
                "violated": viol,
                "unnecessary_fallback_pct": round(100.0 * float(m.get("fallback_on_insertable_rate", 0.0)), 2),
                "h_prod_ms": float(h_obj.get("min", 0.0)) if isinstance(h_obj, dict) else 0.0,
                "h_prod_p50_ms": float(h_obj.get("p50", 0.0)) if isinstance(h_obj, dict) else 0.0,
                "h_safe_finish_ms": float(m.get("H_safe_finish_ms", 0.0)),
                "g_autonomy": float(m.get("G_autonomy", 0.0)),
                "avg_vision_calls": float(m.get("calls_per_episode", 0.0)),
                "unsafe_cert_accepted": int(m.get("unsafe_cert_accepted", 0)),
                "invalid_evidence_accepted": int(m.get("invalid_evidence_accepted", 0)),
                "degraded": int(m.get("degraded", 0)),
                "unassured": int(m.get("unassured", 0)),
            })

    v1_kill = raw_sum.get("timelens_v1", {}).get("brain_kill_mid_maneuver", {})
    of_kill = raw_sum.get("omega_full", {}).get("brain_kill_mid_maneuver", {})
    of_adv = raw_sum.get("omega_full", {}).get("adversarial_faults", {})

    # Normalize deadline_sweep consistently to safe-insertion completion % across the 2 insertable modes!
    sweep = []
    for pt in raw.get("deadline_sweep", []):
        sweep.append({
            "delay_ms": pt["delay_ms"],
            "omega_fixed_prefix": round(100.0 * pt.get("omega_fixed_prefix", {}).get("completed", 0) / 2.0, 1),
            "omega_elastic_prefix": round(100.0 * pt.get("omega_elastic_prefix", {}).get("completed", 0) / 2.0, 1),
            "omega_full": round(100.0 * pt.get("omega_full", {}).get("completed", 0) / 2.0, 1),
            "omega_full_probe": bool(pt.get("omega_full", {}).get("probe")),
        })

    return {
        "config": {
            "trials_per_cell": seeds,
            "total_episodes": int(raw.get("episodes", len(rows) * seeds)),
            "executor_bytes": int(raw.get("executor_bytes", 3400)),
            "dll_sha256": raw.get("dll_sha256", ""),
            "vision_calls_saved_vs_clean": int(raw.get("vision_calls_saved_vs_clean", 0)),
            "simulated_vla_delay_ms": raw.get("simulated_vla_delay_ms", {}),
        },
        "headline_metrics": {
            "timelens_v1_H_prod_ms": (v1_kill.get("H_prod_ms") or {}).get("min", 10),
            "omega_full_H_prod_ms": (of_kill.get("H_prod_ms") or {}).get("min", 0),
            "omega_full_H_prod_p50_ms": (of_kill.get("H_prod_ms") or {}).get("p50", 0),
            "omega_full_H_safe_finish_ms": of_kill.get("H_safe_finish_ms", 0),
            "G_autonomy_ratio": of_kill.get("G_autonomy", 0.0),
            "omega_full_unsafe_certs_accepted": of_adv.get("unsafe_cert_accepted", 0),
            "omega_full_invalid_evidence_accepted": of_adv.get("invalid_evidence_accepted", 0),
        },
        "summary": rows,
        "elasticity_sweep": sweep,
    }


def normalize_dual_arm(raw: dict[str, Any]) -> dict[str, Any]:
    if not raw:
        return {}
    methods = []
    for key in ("uncoordinated_after_kill", "omega_dual_arm_commitments"):
        if key in raw and "summary" in raw[key]:
            s = raw[key]["summary"]
            methods.append({
                "method": key,
                "trials": s.get("trials", 200),
                "collisions": s.get("collisions", 0),
                "min_clearance_mm": s.get("min_clearance_mm", 0.0),
                "moving_min_clearance_mm": s.get("moving_min_clearance_mm", 0.0),
                "dispatched": s.get("dispatched", 0),
                "encroach_rejected": f"{s.get('encroach_rejected', 0)} / {s.get('attempts_per_attack', 0)}",
                "spoof_rejected": f"{s.get('spoof_rejected', 0)} / {s.get('attempts_per_attack', 0)}",
            })
    return {
        "seeds": methods[0]["trials"] if methods else 200,
        "model": raw.get("model", ""),
        "methods": methods,
    }


def build_bundle_payload() -> dict[str, Any]:
    qnx = load_json_opt(OMEGA_RES / "qnx-target" / "omega-qnx-bundle.json") or {"qnx_verified": False}
    z3c = load_json_opt(OMEGA_RES / "z3_certificates.json") or {}
    diff = load_json_opt(OMEGA_RES / "rust-diff-receipt.json") or {}
    ablation = normalize_ablation(load_json_opt(OMEGA_RES / "ablation-results.json") or {})
    dual_host = normalize_dual_arm(load_json_opt(OMEGA_RES / "dual-arm-results.json") or {})
    verus_p = OMEGA_RES / "verus-proof-receipt.txt"
    verus_txt = verus_p.read_text(encoding="utf-8", errors="replace").strip() if verus_p.exists() else ""

    # Trim verbose timeline arrays slightly to keep offline HTML snappy (< 500 KB)
    qnx_compact = dict(qnx)
    if "kev_traces" in qnx_compact:
        kev_c = {}
        for k, v in qnx_compact["kev_traces"].items():
            d = dict(v)
            if "timeline_sample" in d:
                d["timeline_sample"] = d["timeline_sample"][:260]
            kev_c[k] = d
        qnx_compact["kev_traces"] = kev_c
    if "dual_arm" in qnx_compact:
        da = dict(qnx_compact["dual_arm"])
        da.pop("armA_trace", None)
        da.pop("armB_trace", None)
        qnx_compact["dual_arm"] = da

    return {
        "qnx": qnx_compact,
        "z3": z3c,
        "verus_receipt": verus_txt,
        "rust_diff": diff,
        "ablation": ablation,
        "dual_arm_host": dual_host,
    }


def main() -> int:
    ap = argparse.ArgumentParser(description="Build offline TimeLens Omega Future-Branch-Tree Workbench")
    ap.add_argument("--template", type=Path, default=ROOT / "host" / "workbench_omega.template.html")
    ap.add_argument("--output", type=Path, default=ROOT / "host" / "workbench_omega.html")
    args = ap.parse_args()

    payload = build_bundle_payload()
    tpl = args.template.read_text(encoding="utf-8")
    html = tpl.replace("__OMEGA_DATA__", safe_json_embed(payload))
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(html, encoding="utf-8", newline="\n")
    print(
        f"Built {args.output} ({args.output.stat().st_size:,} bytes) "
        f"[qnx_verified={payload['qnx'].get('qnx_verified')}, "
        f"ablation={'yes' if payload['ablation'] else 'pending'}, "
        f"verus={'yes' if payload['verus_receipt'] else 'no'}]"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
