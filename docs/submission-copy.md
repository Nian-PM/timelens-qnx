# TimeLens for QNX 8.0 — Devpost Submission Copy

**Project Name:** TimeLens for QNX 8.0  
**Tagline:** All 744 measured QNX vision jobs met their 75 ms deadline (`0 / 744` misses) and all 884 control ticks met their 40 ms deadline. The gripper still missed by 47.12 mm. TimeLens traces temporal provenance across QNX 8.0 microkernel IPC, Resource Managers, `.kev` traces, and MCP agents.  
**Category:** Developer Tooling & Host Tools  
**Bonus Prizes Targeted:** Best Use of QNX-specific Technologies · Best Codelab / Tutorial (`docs/codelab.md`)  

---

## Inspiration

In real-time robotics and autonomous systems, teams routinely verify that every thread meets its deadline—and still watch the actuator miss its target. When a delayed vision pipeline combines an earlier camera frame with the current pose, when a cache relay republishes an old result with a fresh header timestamp, or when an online calibration update splits version 3 and version 19 across concurrent stages, **every RTOS deadline can stay green while the physical action acts on an inconsistent slice of reality**.

Existing QNX profilers excel at CPU scheduling and thread states, and ROS filters already solve clean timestamp alignment. What was missing for QNX 8.0 developers is a **zero-allocation temporal provenance contract that survives microkernel IPC and caching, enforces safe braking at the Resource Manager boundary, correlates every decision back to real `.kev` kernel traces, and hands verified evidence to AI coding agents without ever putting AI inside the real-time loop**.

---

## What It Does

TimeLens for QNX 8.0 delivers a complete, verified end-to-end stack:

1. **Zero-Allocation 64-Byte Flat-Semilattice Core (`include/timelens.h`, `src/timelens.c`)**  
   Separates **immutable physical observation support** `[obs_min_ns, obs_max_ns]` from **represented state validity** `[state_min_ns, state_max_ns]` and stores full 32-bit `calib_id`, `session_epoch`, `clock_domain`, and `config_domain` with canonical conflict tops (eliminating bitmask hash collisions like calibration `v3` vs `v19`). Verified with **11 test groups, 1,200,329 assertions** on host (ASan/UBSan) AND natively on QNX 8.0 (`results/qnx-target/qnx-core-tests.txt`), plus 5 executable counterexamples of a naive merge design (`make audit-proposal`).

2. **Live 7-Process QNX 8.0 Closed-Loop Microkernel Pipeline (`qnx/tl_*.c`)**  
   Compiled with QNX SDP 8.0 (`qcc 12.2.0`) and executed live on **QNX Neutrino 8.0.0 (`procnto-smp-instr`, 4-core QEMU SMP)** across 7 cooperating real-time processes:
   - **`tl_pose_rm`** (Prio 55 `SCHED_FIFO`, `/dev/timelens/pose`): QNX Resource Manager maintaining a fixed-capacity ring buffer and serving `devctl(DCMD_TL_POSE_INTERP)` paired with real `tl_interpolate()` tokens.
   - **`tl_actuator_rm`** (Prio 60 `SCHED_FIFO`, `/dev/timelens/actuator`): QNX Resource Manager running `tl_evaluate()` timed with `ClockCycles()` (`min 1.75 µs`, `p50 4.32 µs`, `p95 5.84 µs`), enforcing slew-rate-limited safe braking (`≤ 4.0 m/s²`), and pushing lock-free records into a **Wait-Free SPSC POSIX shared-memory ring** (`/dev/shmem/timelens_evidence_ring`, **884 / 884 exported, 0 drops**).
   - **`tl_cache_relay`** (Prio 40 `SCHED_FIFO`, `name_attach("timelens-relay-v1")`): 3-IOV `MsgSendv`/`MsgReceivev` server with live fault injection (`cache_retimestamp`, `unknown_lineage`).
   - **`tl_vision_node`** (Prio 45 `SCHED_FIFO`, 2 workers): tracks released, completed, and overwritten jobs explicitly across all 12 live episodes (**744 released, 744 completed, 0 overwritten, 0 / 744 vision deadline misses**, max `66.428 ms < 75 ms` budget).
   - **`tl_pose_pub`** (Prio 55 `SCHED_FIFO`), **`tl_controller`** (Prio 50 `SCHED_FIFO`, **0 / 884 control deadline misses**; 2 QEMU VM stalls disclosed), and **`tl_exporter`** (Prio 10 `SCHED_RR`).

3. **QNX-Exclusive Tier-0 Transparent Pathspace Interposition (`qnx/tl_interposer.c` + `qnx/tl_legacy_ctrl.c`)**  
   Mounts transparently *in front of* `/dev/timelens/actuator` using **`resmgr_attach(..., _RESMGR_FLAG_BEFORE)`**. Protects an unmodified standard POSIX controller binary (**0 `#include "timelens.h"`**, unchanged SHA-256 `c30dd4c9...c8f7`) against `9.5 m/s` overspeed, `NaN`, slew spikes, and inter-write arrival gaps (next-write check, not an independent timer watchdog), propagating downstream write errors without advancing delivered velocity state—while honestly stamping every receipt `TIER0_IO_ENVELOPE_ONLY / internal_compute_verified=false`.

4. **Full-Episode Kernel-to-Action `.kev` Correlator & Offline 4-View Evidence Lab (`host/parse_kev.py`, `host/workbench.html`)**  
   Captures real `tracelogger` `.kev` files (`88,696` `traceprinter` lines, **0 buffer drops**, **73/73 = 100%** application tick coverage including the **rejected close at seq #38 (`t = 1.50 s`)**), reports server `THRUNNING` priority elevations consistent with QNX IPC priority inheritance (`tl_actuator_rm [45→50→55]`, `tl_pose_rm [50→55]`, `tl_cache_relay [45→50]`), and renders everything alongside our **4,000-run host Monte Carlo matrix** in a zero-dependency HTML Workbench verified in real Chrome across all 4 views (`lab`, `kev`, `tier0`, `mcp`) at desktop (`1440×960`) and mobile (`390×844`) with 0 page errors.

5. **Agentic MCP Debugger (`host/timelens_mcp.py`)**  
   A zero-dependency JSON-RPC 2.0 Model Context Protocol server exposing 6 evidence-grounded tools with explicit `host_matrix` and `qnx_live` policy profiles and zero silent cross-source fallback (**15/15 tests pass**). Strictly enforces `rt_control_loop_ai: false`: AI never enters QNX's hard real-time actuation loop; it diagnoses verified `.kev` traces and 64-byte token receipts offline and tests counterfactual repairs deterministically.

---

## Why QNX 8.0 Is the Right Foundation

- **`_RESMGR_FLAG_BEFORE` Pathspace Interposition:** Linux requires invasive root FUSE mounts or eBPF hooks to interpose on device I/O; QNX 8.0 provides native user-space pathname interposition in one flag, enabling zero-code-change Tier-0 actuator protection alongside Tier-1 semantic guards.
- **Synchronous 3-IOV Message Passing + Microkernel Priority Inheritance:** `MsgSendv`/`MsgReceivev` carries `[header | 64B tl_token | payload]` without user-space buffer repacking while QNX's microkernel elevates server running priorities to match high-priority clients—directly observed in our `.kev` `THRUNNING` traces across `tl_cache_relay`, `tl_pose_rm`, and `tl_actuator_rm`.
- **Least-Privilege Daemons (`procmgr_ability`) & Instrumented Kernel (`procnto-smp-instr`):** Every Resource Manager locks & drops `SPAWN_SETUID`/`REBOOT`/`MOUNTIFS` after binding (`procmgr_ability_rc=0`), and `TraceEvent(_NTO_TRACE_INSERTSUSEREVENT)` binds application decisions directly to microsecond kernel scheduling events inside `tracelogger`.

---

## Scientific Honesty & Verified Boundaries

- **Fair Baselines:** On clean inputs, conventional `header_alignment` and `timelens` both achieve 200/200 hits in the 4,000-run host matrix and both hit on live QNX 8.0 (`4.34 mm` and `2.84 mm`).
- **Blocked Work ≠ Success:** Inhibited closes (`cache_retimestamp`, `calibration_mix`, `unknown_lineage`, `gate_only`) are explicitly counted as lost work; `unknown_lineage` demonstrates the real availability cost of conservative provenance refusal.
- **Negative Control Preserved:** In `unmodeled_slip`, an unobserved 30 mm physical jump defeats both `header_alignment` and `timelens` (200/200 host misses; `30.08 mm` live QNX 8.0 miss with `PASS` metadata). Compatible metadata does not guarantee physical truth.
- **Clear Evidence Separation:** Host Monte Carlo runs, logical-time QNX `motion_replay_qnx` (`20/20` cells matching Python within `≤ 4.45e-13 mm`), live 7-process QNX 8.0 QEMU runs, and `timelens_native` (`10/10` PASS + `50 ms` delay expiry) are strictly labeled and never conflated. No physical hardware robot or formal WCET certificate is claimed.

---

## Built With

C11 · QNX SDP 8.0 (`qcc 12.2.0`, `procnto-smp-instr`, `resmgr`, `devctl`, `MsgSendv`, `procmgr_ability`, `shm_open`, `TraceEvent`, `tracelogger`, `traceprinter`, `ClockCycles`) · QEMU x86_64 · Python 3 (stdlib) · Model Context Protocol (JSON-RPC 2.0) · Vanilla HTML5 / Canvas / CSS (zero dependencies)
