# TimeLens for QNX 8.0 → **TimeLens Ω (The Physical Continuation Kernel)**

<p align="center">
  <img src="results/omega/workbench-omega-tree.png" alt="TimeLens Omega Causal Continuation Workbench" width="49%" />
  <img src="results/omega/omega-ablation-charts.png" alt="TimeLens Omega 14,400-Run Fair Ablation Results" width="49%" />
</p>

<p align="center">
  <strong>▶ <a href="https://www.youtube.com/watch?v=8bpbrj6Kn7M">Demo Video (2m 40s, YouTube)</a></strong>
</p>

> **TimeLens Ω — Verified Full Delivery (2026-12-15, Post-Audit v3 Hardened)**: **TimeLens Ω — The Physical Continuation Kernel** (*"Install executable futures. Preserve them through failure."*) is implemented, formally verified, cold-audited three times, and target-validated on **QNX 8.0.0 (`procnto-smp-instr`)** alongside the intact **`v1-baseline`** (`777a78b`) substrate below:
> - **Formal Verification**: Z3 5.5.0 conditional geometric composition (12 primitives, **9/9** declared 20 ms `W_ext` reachability proofs, **85/432** transitions, non-diagonal $D=1024$ Farkas witness, arity-3 minimal hypergraph) + **Verus 0.2026.12.13 (`48 verified, 0 errors`, 0 `admit`/0 `assume`, abstract math lemmas)** + **`#![no_std]` Rust ↔ C11 v3 Differential (`350,000` cases / `1,500,000` comparisons / `0` mismatches, DLL `C9BAFBF7...7B4C845`)**.
> - **Real QNX 8.0.0 Five-Act《Kill the Brain》& Dual-Arm Simultaneous `SIGKILL`**: Native C11 core **79/79 PASS (`qcc 12.2.0 -Werror`)**; all 8 live acts pass on `QNX timelens-qnx8 8.0.0 x86_64` with genuine automatic `CLOCK_MONOTONIC` 160 ms vision-silence detection (Act 1 live tactile control `sent_vis_false=0` while vision healthy; Act 3 & Act 4 auto-detect silence), one-way SipHash-2-4 PRF subkeys, immutable predicate-to-origin authority, latched `UNASSURED` emergency stop, vertical-first deep-slot extraction & live runtime entry gates; Act 4 `.kev` (**207,247 lines, 0 drops**) captures kernel `PROCDESTROY` of `tl_omega_brain` (`468.625 ms`) & `tl_omega_vision` (`469.959 ms`) followed by **253 uninterrupted local ticks** into `PRIM_SEATED_HOLD` (`0` violations); Dual-Arm `.kev` (**200,763 lines, 0 drops**) survives simultaneous dual-planner `SIGKILL` (`498` post-kill ticks, `100.0 mm` center separation, **`30.0 mm` dynamically verified certified envelope gap**, `0` collisions).
> - **14,400-Run 9-Way Fair Ablation + 200-Seed Dual-Arm + Chrome Workbench + MCP**: `omega_full` via compiled C11 `tl_omega.dll` achieves **`139 / 139` safe insertions (`0` violations)** on **`brain_kill_pre_branch`** (kill at 10–30 ms before first 48 ms vision frame arrives) and **`vision_outage_probe`** where **every non-tactile baseline—including equal-SipHash-authentication `precomputed_funnel_auth`—scores `0 / 139`** (`1,310 ms` sampled min post-kill productive motion vs `110 ms` Funnel* and `10 ms` v1); `0/2,400` invalid evidence accepted, `0/600` unsafe certs accepted, `0/200` dual-arm collisions (`100/200` conservative dispatch disclosed), honest `unmodeled_slip` negative control preserved (`17` full-episode QNX violations / peak `90.64 N`, latched `UNASSURED`); offline 5-view Workbench (`host/workbench_omega.html`, **13/13 Chromium PASS** across desktop + all 5 mobile views); 12-tool `timelens-mcp` (**22/22 PASS**, `rt_control_loop_ai: false`).
> - See **[docs/timelens-omega-spec.md](docs/timelens-omega-spec.md)**, **[docs/claims-and-evidence.md](docs/claims-and-evidence.md)**, and **[docs/submission-copy.md](docs/submission-copy.md)** for full receipts and explicit scope boundaries (all `v1-baseline` receipts below remain strictly untouched).

---

## Verified Baseline Delivery (`v1-baseline`, 15 December 2026)

**All 744 measured QNX vision jobs met their 75 ms deadline (`0 / 744` misses) and all 884 control ticks met their 40 ms deadline (`0 / 884` misses). The gripper still missed by `47.12 mm`.**

TimeLens v1 is an open-source **microkernel temporal provenance engine, QNX 8.0 Resource Manager suite, `.kev` kernel-to-action workbench, and MCP agent debugger** that makes time, provenance, and configuration bugs inspectable and enforceable at the actuator boundary.

---

## Verified Delivery Status — 15 December 2026

| Component | Verified Status & Recorded Evidence |
|---|---|
| **C11 Semantic Core** (`include/timelens.h`, `src/timelens.c`) | 64-byte zero-allocation flat-semilattice token; **11 test groups, 1,200,329 assertions** pass on host (ASan/UBSan) AND natively on QNX 8.0 (`results/qnx-target/qnx-core-tests.txt`), plus 5 executable proposal counterexamples (`results/proposal-audit.txt`) |
| **Live 7-Process QNX 8.0 Pipeline** (`qnx/tl_*.c`) | Compiled with **QNX SDP 8.0 `qcc 12.2.0`** and executed on **QNX 8.0.0 (`procnto-smp-instr`, 4-core QEMU SMP)** across 7 cooperating processes (`tl_pose_rm`, `tl_actuator_rm`, `tl_pose_pub`, `tl_vision_node`, `tl_cache_relay`, `tl_controller`, `tl_exporter`): 12 real-time episodes, **0 / 744 vision misses** (744 released, 744 completed, 0 overwritten, max `66.428 ms < 75 ms`), **0 / 884 control misses** (2 QEMU VM stalls disclosed), **884 / 884** wait-free SHM ring exports (**0 drops**), `tl_evaluate()` `ClockCycles()` **`p50 = 4.32 µs` (`min = 1.75 µs`)** |
| **Full-Episode `.kev` Kernel Trace & Priority Observations** | 3 real `.kev` traces captured via `tracelogger` & decoded via `traceprinter` (`host/parse_kev.py`): **88,696 trace lines**, **0 buffer drops**, **73 / 73 (100%)** application tick coverage & gate-eval reconciliation including **rejected close seq #38 (`t = 1.50 s`)**; server `THRUNNING` priority elevations consistent with QNX IPC priority inheritance (`tl_actuator_rm [45→50→55]`, `tl_pose_rm [50→55]`, `tl_cache_relay [45→50]`) |
| **Tier-0 `_RESMGR_FLAG_BEFORE` Interposer** (`qnx/tl_interposer.c`) | Transparently intercepts an unmodified POSIX controller (`qnx/tl_legacy_ctrl.c`, **0 `#include "timelens.h"`**, SHA-256 `c30dd4c9...c8f7`): clamps `9.5 m/s` overspeed & slew spikes, safe-brakes `NaN` & inter-write gaps (next-write check, not an independent timer watchdog), propagates downstream write errors cleanly, emits 8 `.kev` markers, and honestly labels `TIER0_IO_ENVELOPE_ONLY / internal_compute_verified=false` |
| **Native 3-IOV IPC Acceptance & Motion Replay on QNX 8.0** | `timelens_native`: **10 / 10 PASS** (exit 0) + 50 ms delay expiry rejected (0 commits) + 6/6 `.kev` reconciliation. `motion_replay_qnx`: **20 / 20** cells on QNX 8.0 match Python within **`≤ 4.45e-13 mm`** |
| **4,000-Run Host Monte Carlo Matrix** (`host/experiments.py`) | 4 methods × 5 scenarios × 200 seeds = **4,000** closed-loop runs with fair baselines, `gate_only` ablation, `unknown_lineage` cost, and `unmodeled_slip` negative control |
| **Zero-Dependency 4-View Workbench** (`host/workbench.html`) | Self-contained offline HTML: **92 JS checks + headless Chrome PASS** across all 4 views (`lab`, `kev`, `tier0`, `mcp`) at `1440×960` and `390×844` with **0 page errors** |
| **Agentic MCP Debugger** (`host/timelens_mcp.py`) | Pure-Python JSON-RPC 2.0 MCP server (6 tools, `host_matrix` & `qnx_live` profiles, no silent fallback, **15/15 tests pass**). Strictly enforces `rt_control_loop_ai: false` — AI diagnoses verified `.kev`/token evidence offline and never enters QNX's RT loop |

---

## Visual Tour (Real Chrome Captures from `host/workbench.html`)

- **View 01 — Closed-Loop Action Lab** (`results/workbench-preview.png`): Side-by-side closed-loop comparison (`Header alignment` vs `TimeLens`), pinned Action Inspector (`t = 1.500 s`), live QNX 8.0 target receipt strip, and declared dependency trace.
- **View 02 — QNX 8.0 Kernel Trace (`.kev`) & Priority Observations** (`results/workbench-kev.png`): Real microkernel swimlane from `timelens-pipeline-cache.kev` covering 100% (73/73) of ticks including seq #38 rejected close, `THRUNNING` server priority table, and all 12 live QNX target episodes.
- **View 03 — Tier-0 (`_RESMGR_FLAG_BEFORE`) & Native IPC** (`results/workbench-tier0.png`): Unmodified legacy binary SHA-256 + 8 intercepted writes alongside the 10/10 `timelens_native` IPC acceptance table.
- **View 04 — Agentic MCP Debugger & Counterfactual Lab** (`results/workbench-mcp.png`): Interactive deterministic contract & kinematic error-bound evaluator + `timelens-mcp` JSON-RPC tool catalog.

Open `host/workbench.html` directly in any browser — no server, build step, or network required.

---

## How TimeLens Leverages Unique QNX 8.0 Microkernel Capabilities

| QNX 8.0 Microkernel Capability | Exact Implementation | Verified QNX 8.0 Target Receipt |
|---|---|---|
| **Pathname-Space Interposition (`resmgr_attach` + `_RESMGR_FLAG_BEFORE`)** | `qnx/tl_interposer.c` (`io_write`, `main`) | Mounts transparently in front of `/dev/timelens/actuator`; guards unmodified `tl_legacy_ctrl` (0 `timelens.h` includes, SHA-256 `c30dd4c9...c8f7`), propagating downstream write errors and logging `tier0-interposer.jsonl` + `tier0-interposer.kev` |
| **Custom Resource Managers (`dispatch_create`, `iofunc_*`, `devctl`)** | `qnx/tl_pose_rm.c` (`/dev/timelens/pose`), `qnx/tl_actuator_rm.c` (`/dev/timelens/actuator`) | Serves zero-allocation historical pose interpolation (`tl_interpolate()`) and Tier-1 actuator gating (`tl_evaluate()`) with `DCMD_TL_*` typed `devctl` contracts |
| **3-IOV Scatter/Gather Synchronous IPC (`MsgSendv`, `MsgReceivev`, `MsgReplyv`)** | `qnx/native.c`, `qnx/tl_pipeline.c` (`run_relay`, `run_vision`, `run_controller`) | Transmits `[header \| 64B tl_token \| payload]` without application-layer buffer copying; compile-time `_Static_assert` verifies first receive IOV fits `struct _pulse` |
| **Real-Time Scheduling & Running-Priority Elevations (`SCHED_FIFO`)** | `qnx/run_qnx_target_suite.sh`, `qnx/tl_pipeline.c`, `host/parse_kev.py` | Directly observed in `timelens-pipeline-cache.kev` `THRUNNING` states (consistent with QNX IPC priority inheritance): `tl_actuator_rm [45 → 50 → 55]`, `tl_pose_rm [50 → 55]`, `tl_cache_relay [45 → 50]` |
| **Absolute Monotonic Timeouts, Unblock Pulses & `MsgCurrent()`** | `qnx/native.c` (`TimerTimeout(TIMER_ABSTIME)`, `_PULSE_CODE_UNBLOCK`, `MsgCurrent`) | Verified on QNX 8.0: `cancel` case unblocks cleanly (`ETIMEDOUT` / `ECANCELED`, 0 commits); `50 ms` delay fault rejected expired |
| **Least-Privilege Hardening (`procmgr_ability`) & `procmgr_timer_tolerance`** | `qnx/tl_pose_rm.c`, `qnx/tl_actuator_rm.c`, `qnx/tl_interposer.c`, `qnx/native.c` | All 3 Resource Managers lock & drop `SPAWN_SETUID` / `REBOOT` / `MOUNTIFS` after binding (`procmgr_ability_rc=0`) and opt out of timer coalescing |
| **Wait-Free SPSC Shared Memory Ring (`shm_open` + C11 Atomics)** | `qnx/tl_actuator_rm.c`, `qnx/tl_pipeline.c` (`run_exporter`) | Priority-60 actuator writes lock-free evidence into `/dev/shmem/timelens_evidence_ring`; Priority-10 exporter drains **884 / 884** records with **0 drops** and explicit drop accounting |
| **Instrumented Kernel Tracing (`TraceEvent(_NTO_TRACE_INSERTSUSEREVENT)` + `tracelogger` + `ClockCycles()`)** | `qnx/native.c`, `qnx/tl_*.c`, `host/parse_kev.py` | Captures 88,696 `procnto-smp-instr` lines across 4 SMP cores with **0 drops**, **73/73 (100%)** application tick coverage including rejected close seq #38, and `ClockCycles()` `p50 = 4.32 µs` (`min = 1.75 µs`) |

---

## Live QNX 8.0 7-Process Closed-Loop Results (`procnto-smp-instr`)

All 12 live closed-loop episodes ran on QNX 8.0.0 x86_64 across 7 cooperating real-time processes with **0 / 744 vision deadline misses** (75 ms budget, max observed `66.428 ms`, 0 dropped/overwritten jobs), **0 / 884 control deadline misses**, and **2 QEMU VM stalls** disclosed (`clean/latest_pose` and `clean/header_alignment`):

| Scenario | Method | Accepted | Hit (`≤8 mm`) | Pick Error | Real QNX Takeaway |
|---|---|---:|---:|---:|---|
| `clean` | `latest_pose` | Yes | No | **47.12 mm** | **0 vision & 0 control deadline misses — yet gripper missed by 47.1 mm** |
| `clean` | `header_alignment` | Yes | **Yes** | **4.34 mm** | Fair conventional baseline hits cleanly |
| `clean` | `gate_only` | No | No | 459.06 mm | Ablation: rejecting without repair loses 100% clean work |
| `clean` | **`timelens`** | Yes | **Yes** | **2.84 mm** | Hits inside 8 mm window with 0 VM stalls |
| `cache_retimestamp` | `header_alignment` | Yes | No | **351.06 mm** | Fooled by rewritten fresh header — wrong close |
| `cache_retimestamp` | **`timelens`** | **Inhibited** | — | 109.20 mm | Preserved `obs_min_ns`, blocked stale cache (seq #38 captured in `.kev`), braked at ≤4 m/s² |
| `calibration_mix` | `header_alignment` | Yes | No | **38.57 mm** | Fooled by v19 vs v3 extrinsic mismatch — wrong close |
| `calibration_mix` | **`timelens`** | **Inhibited** | — | 122.44 mm | Flat-semilattice join caught v3/v19 conflict without hash collision |
| `unknown_lineage` | `header_alignment` | Yes | **Yes** | **1.61 mm** | Numerically valid frame hits |
| `unknown_lineage` | **`timelens`** | **Inhibited** | — | 142.13 mm | Explicit availability cost of conservative unverified policy |
| `unmodeled_slip` | `header_alignment` | Yes | No | **29.91 mm** | Missed unobserved 30 mm physical slip |
| `unmodeled_slip` | **`timelens`** | Yes | No | **30.08 mm** | **Honest negative control**: valid metadata ≠ physical truth |

---

## Quick Start — Reproduce Everything

### 0. TimeLens Ω — Formal Proofs, C11/Rust Differential, 14,400-Run 9-Way Ablation, Dual-Arm & QNX 8.0
```sh
# M1: Regenerate & verify 12-primitive Z3 5.5.0 contracts, 20 ms W_ext proofs & Farkas witnesses
uv run --with z3-solver python compiler/certificate_generator.py

# M2: Build C11 Omega kernel (Linux/POSIX: `make omega omega-test`; Windows MSVC: `pwsh -File tools/build_omega_dll.ps1`)
#     Run Verus proofs (48 verified, 0 errors, 0 admit/assume) & 350k Rust <-> C11 differential
verus rust/tl_omega_core/verus/tl_omega_proofs.rs
cargo test --release --manifest-path rust/tl_omega_core/Cargo.toml -- --nocapture

# M4 & M5: 14,400-run 9-way fair ablation (incl. equal-auth Funnel & Pre-Branch Kill) + 200-seed Dual-Arm
python3 experiments/omega_ablation.py
python3 experiments/dual_arm_commitments.py

# M3 (QNX SDP 8.0): Cross-compile all 6 native TimeLens Omega QNX binaries (incl. test_omega_core_qnx)
make -C qnx omega QNX_VARIANT=gcc_ntox86_64
# On QNX 8.0 target: /data/timelens-omega/run_omega_qnx_suite.sh /data/timelens-omega
# On host (after traceprinter decode): python3 host/parse_omega_qnx.py

# M6: Rebuild & browser-verify 5-view Future-Branch-Tree Workbench (13/13 checks) + 12-tool MCP server (22/22)
python3 host/build_omega_workbench.py
python3 tests/verify_omega_workbench_browser.py
python3 tests/test_mcp.py
```

### 1. Preserved `v1-baseline` — Core Tests, Counterexamples, 4,000-Run Simulation & Workbench
```sh
make all test audit-proposal
python3 host/experiments.py --trials 200
python3 host/build_workbench.py
node tests/test_workbench_logic.cjs
python3 tests/test_mcp.py
```

### 2. Cross-Compile All QNX 8.0 Binaries (`qcc`)
```sh
# Activate QNX SDP 8.0 environment first (qnxsdp-env.sh or qnxsdp-env.bat)
sh tools/qnx-preflight.sh
make -C qnx native qnx-motion qnx-system QNX_VARIANT=gcc_ntox86_64
```

### 3. Run on QNX 8.0 Target (QEMU x86_64) & Parse Real `.kev` Traces
```sh
# On QNX 8.0 target (after copying binaries + qnx/run_qnx_target_suite.sh to /data/timelens):
/data/timelens/run_qnx_target_suite.sh /data/timelens

# On host (after pulling .kev + JSONL receipts into results/qnx-target/):
traceprinter -f results/qnx-target/timelens-pipeline-cache.kev -o results/qnx-target/timelens-pipeline-cache.trace.txt
python3 host/parse_kev.py
python3 host/build_workbench.py
```

### 4. Connect an AI Coding Agent via `timelens-mcp`
```sh
# Stdio MCP server (Claude Code / Cursor / Antigravity / Codex):
python3 host/timelens_mcp.py

# Or invoke any tool directly from the CLI:
python3 host/timelens_mcp.py --tool timelens_system_status
python3 host/timelens_mcp.py --tool timelens_correlate_kev --args '{"trace":"pipeline_cache"}'
python3 host/timelens_mcp.py --tool timelens_inspect_action --args '{"scenario":"cache_retimestamp","method":"timelens","source":"qnx_live"}'
```

---

## Key Documentation
- **[docs/timelens-omega-spec.md](docs/timelens-omega-spec.md)** — **TimeLens Ω — The Physical Continuation Kernel** architecture specification (implemented, formally verified & target-validated)
- **[docs/claims-and-evidence.md](docs/claims-and-evidence.md)** — Verified claims vs. explicit honest boundaries (both `v1-baseline` and TimeLens Ω v2)
- **[host/workbench_omega.html](host/workbench_omega.html)** — Zero-dependency 5-view TimeLens Ω Future-Branch-Tree Workbench (13/13 headless Chrome PASS, 0 mobile overflow on all 5 views)
- **[results/omega/ablation-summary.md](results/omega/ablation-summary.md)** — Complete 14,400-run 9-way fair ablation tables & findings (including equal-auth `Funnel*` & `Pre-Branch Kill` `139 vs 0`)
- **[docs/codelab.md](docs/codelab.md)** — Hands-on 20-minute QNX 8.0 Codelab (*v1-baseline*)
- **[docs/submission-copy.md](docs/submission-copy.md)** — Devpost submission copy (updated for TimeLens Ω v3 + preserved v1 substrate)
- **[docs/demo-script-en.md](docs/demo-script-en.md)** — Demonstration video script (updated for TimeLens Ω <3-min cinema demo)
- **[qnx/README.md](qnx/README.md)** — Detailed QNX 8.0 native architecture, API corrections, and target receipts
- **[docs/research-notes.md](docs/research-notes.md)** — Competition research, prior art, and fair baseline design

## License & Scope
MIT License (`LICENSE`). No proprietary QNX SDK, images, headers, or binaries are redistributed. TimeLens is an engineering diagnostic prototype; it makes no safety certification, formal WCET proof, or physical-robot safety claim.
