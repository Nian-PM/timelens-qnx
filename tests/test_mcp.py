#!/usr/bin/env python3
"""Automated JSON-RPC 2.0 & tool-contract tests for host/timelens_mcp.py."""
from __future__ import annotations

import json
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
MCP = ROOT / "host/timelens_mcp.py"


def send_rpc_batch(messages: list[dict]) -> list[dict]:
    payload = "".join(json.dumps(m) + "\n" for m in messages)
    proc = subprocess.run(
        [sys.executable, str(MCP)],
        input=payload,
        capture_output=True,
        text=True,
        check=True,
    )
    return [json.loads(line) for line in proc.stdout.splitlines() if line.strip()]


def main() -> int:
    # 1. Protocol handshake + tools/list + all 6 tools over real stdio JSON-RPC
    msgs = [
        {"jsonrpc": "2.0", "id": 1, "method": "initialize", "params": {}},
        {"jsonrpc": "2.0", "method": "notifications/initialized"},
        {"jsonrpc": "2.0", "id": 2, "method": "ping"},
        {"jsonrpc": "2.0", "id": 3, "method": "tools/list"},
        {"jsonrpc": "2.0", "id": 4, "method": "tools/call",
         "params": {"name": "timelens_system_status", "arguments": {}}},
        {"jsonrpc": "2.0", "id": 5, "method": "tools/call",
         "params": {"name": "timelens_list_incidents", "arguments": {"source": "all"}}},
        {"jsonrpc": "2.0", "id": 6, "method": "tools/call",
         "params": {"name": "timelens_inspect_action",
                    "arguments": {"scenario": "cache_retimestamp", "method": "timelens", "source": "qnx_live"}}},
        {"jsonrpc": "2.0", "id": 7, "method": "tools/call",
         "params": {"name": "timelens_inspect_action",
                    "arguments": {"scenario": "unmodeled_slip", "method": "timelens", "source": "qnx_live"}}},
        {"jsonrpc": "2.0", "id": 8, "method": "tools/call",
         "params": {"name": "timelens_correlate_kev",
                    "arguments": {"trace": "pipeline_cache"}}},
        {"jsonrpc": "2.0", "id": 9, "method": "tools/call",
         "params": {"name": "timelens_verify_tier0_interposition", "arguments": {}}},
        {"jsonrpc": "2.0", "id": 10, "method": "tools/call",
         "params": {"name": "timelens_run_counterfactual",
                    "arguments": {"obs_age_ms": 233.3, "calib_id": 3, "pose_calib_id": 19}}},
        {"jsonrpc": "2.0", "id": 11, "method": "tools/call",
         "params": {"name": "timelens_run_counterfactual",
                    "arguments": {"obs_age_ms": 60.0, "state_skew_ms": 0.5, "calib_id": 3, "pose_calib_id": 3}}},
        {"jsonrpc": "2.0", "id": 12, "method": "tools/call",
         "params": {"name": "timelens_run_counterfactual",
                    "arguments": {"profile": "qnx_live", "obs_age_ms": 150.0, "state_skew_ms": 10.0, "calib_id": 3, "pose_calib_id": 3}}},
        {"jsonrpc": "2.0", "id": 13, "method": "tools/call",
         "params": {"name": "timelens_inspect_action",
                    "arguments": {"scenario": "cache_retimestamp", "method": "gate_only", "source": "qnx_live"}}},
        {"jsonrpc": "2.0", "id": 14, "method": "tools/call",
         "params": {"name": "nonexistent_tool", "arguments": {}}},
        {"jsonrpc": "2.0", "id": 15, "method": "tools/call",
         "params": {"name": "timelens_omega_status", "arguments": {}}},
        {"jsonrpc": "2.0", "id": 16, "method": "tools/call",
         "params": {"name": "timelens_omega_inspect_act",
                    "arguments": {"label": "act4_kill_brain_productive"}}},
        {"jsonrpc": "2.0", "id": 17, "method": "tools/call",
         "params": {"name": "timelens_omega_ablation", "arguments": {}}},
        {"jsonrpc": "2.0", "id": 18, "method": "tools/call",
         "params": {"name": "timelens_omega_verify_admission",
                    "arguments": {"vision_rt_ms": 48, "allow_elastic_prefix": True}}},
        {"jsonrpc": "2.0", "id": 19, "method": "tools/call",
         "params": {"name": "timelens_omega_verify_admission",
                    "arguments": {"vision_rt_ms": 999, "vision_available": False, "tactile_available": True}}},
        {"jsonrpc": "2.0", "id": 20, "method": "tools/call",
         "params": {"name": "timelens_omega_dual_arm", "arguments": {}}},
        {"jsonrpc": "2.0", "id": 21, "method": "tools/call",
         "params": {"name": "timelens_omega_proofs", "arguments": {}}},
    ]

    resps = send_rpc_batch(msgs)
    by_id = {r["id"]: r for r in resps}

    assert by_id[1]["result"]["serverInfo"]["name"] == "timelens-qnx-mcp"
    assert by_id[2]["result"] == {}
    tool_names = {t["name"] for t in by_id[3]["result"]["tools"]}
    assert len(tool_names) == 12

    # Check system status
    st = json.loads(by_id[4]["result"]["content"][0]["text"])
    assert st["rt_control_loop_ai"] is False
    assert st["qnx_target_verified"] is True
    assert "QNX" in st["qnx_target_uname"]
    assert st["qnx_live_6proc_episodes"] == 12
    assert st["host_monte_carlo_runs"] == 4000

    # Check incidents
    inc = json.loads(by_id[5]["result"]["content"][0]["text"])
    assert inc["count"] >= 30

    # Check cache_retimestamp diagnosis
    d_cache = json.loads(by_id[6]["result"]["content"][0]["text"])
    assert d_cache["diagnosis"]["root_cause_category"] == "RETIMESTAMPED_STALE_CACHE"
    assert d_cache["diagnosis"]["rt_control_loop_ai"] is False

    # Check unmodeled_slip honest boundary diagnosis
    d_slip = json.loads(by_id[7]["result"]["content"][0]["text"])
    assert d_slip["diagnosis"]["root_cause_category"] == "UNMODELED_PHYSICAL_DISTURBANCE"

    # Check .kev correlation
    kev = json.loads(by_id[8]["result"]["content"][0]["text"])
    assert kev["total_trace_lines"] > 1000
    assert kev["buffer_drop_lines"] == 0
    assert kev["reconciliation"]["kev_gate_eval_events"] > 0

    # Check Tier-0 interposer verification
    t0 = json.loads(by_id[9]["result"]["content"][0]["text"])
    assert t0["legacy_binary_zero_timelens_includes"] is True
    assert t0["total_intercepted_writes"] == 8
    assert t0["clamped"] >= 2 and t0["safe_braked"] >= 2

    # Check counterfactual: stale + calib split -> INHIBIT
    cf1 = json.loads(by_id[10]["result"]["content"][0]["text"])
    assert cf1["accepted"] is False
    assert "OBSERVATION_AGE" in cf1["reasons"]
    assert "CALIBRATION" in cf1["reasons"]
    assert "UNCERTAINTY_BUDGET" in cf1["reasons"]

    # Check counterfactual: clean -> PERMIT
    cf2 = json.loads(by_id[11]["result"]["content"][0]["text"])
    assert cf2["accepted"] is True
    assert cf2["reasons"] == ["PASS"]

    # Check qnx_live profile counterfactual (150ms age & 10ms skew allowed under QNX live budget)
    cf3 = json.loads(by_id[12]["result"]["content"][0]["text"])
    assert cf3["profile"] == "qnx_live"
    assert cf3["accepted"] is True

    # Check missing QNX episode does NOT silently fall back to host_matrix
    assert by_id[13]["result"]["isError"] is True
    miss_ep = json.loads(by_id[13]["result"]["content"][0]["text"])
    assert "error" in miss_ep

    # Check unknown tool error
    assert "error" in by_id[14] and by_id[14]["error"]["code"] == -32601

    # Check TimeLens Omega MCP tools (rt_control_loop_ai: false strictly enforced)
    ost = json.loads(by_id[15]["result"]["content"][0]["text"])
    assert ost["rt_control_loop_ai"] is False
    assert ost["qnx_omega_verified"] is True
    assert ost["qnx_acts_recorded"] == 8
    assert ost["qnx_act4_kev_drops"] == 0
    assert ost["verus_zero_errors"] is True
    assert ost["z3_non_diagonal_farkas"] >= 1

    oact = json.loads(by_id[16]["result"]["content"][0]["text"])
    assert oact["rt_control_loop_ai"] is False
    assert oact["act_receipt"]["prim_name"] == "PRIM_SEATED_HOLD"
    assert oact["act_receipt"]["safety_violations"] == 0

    oabl = json.loads(by_id[17]["result"]["content"][0]["text"])
    assert oabl["rt_control_loop_ai"] is False
    assert oabl["episodes"] == 14400
    assert oabl["omega_full_adversarial"]["unsafe_cert_accepted"] == 0
    assert oabl["omega_full_adversarial"]["invalid_evidence_accepted"] == 0

    oadm1 = json.loads(by_id[18]["result"]["content"][0]["text"])
    assert oadm1["admitted"] is True and oadm1["effective_deadline_ms"] == 55.0 and oadm1["slack_ms"] == 7.0

    oadm2 = json.loads(by_id[19]["result"]["content"][0]["text"])
    assert oadm2["admitted"] is True and oadm2["used_tactile_probe"] is True

    odual = json.loads(by_id[20]["result"]["content"][0]["text"])
    assert odual["qnx_live_dual_arm"]["kev_drops"] == 0
    assert odual["host_monte_carlo_dual_arm"]["omega_dual_arm_commitments"]["collisions"] == 0

    oproof = json.loads(by_id[21]["result"]["content"][0]["text"])
    assert oproof["z3_certificates"]["three_way_hypergraph_verified"] is True
    assert oproof["rust_c11_differential"]["mismatches"] == 0

    # 2. Content-Length framing check
    body = json.dumps({"jsonrpc": "2.0", "id": 99, "method": "ping"})
    framed = f"Content-Length: {len(body)}\r\n\r\n{body}"
    proc = subprocess.run([sys.executable, str(MCP)], input=framed,
                          capture_output=True, text=True, check=True)
    assert "Content-Length:" in proc.stdout and '"id": 99' in proc.stdout

    print("MCP_TESTS_PASS: 22/22 checks (15 preserved v1 + 7 TimeLens Omega tools, stdio JSON-RPC, Content-Length framing, rt_control_loop_ai=false)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
