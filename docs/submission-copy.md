# TimeLens Ω (The Physical Continuation Kernel) for QNX 8.0 — Devpost Submission Copy

**Project Name:** TimeLens Ω — The Physical Continuation Kernel for QNX 8.0  
**Tagline:** *When software stops executing, physics continues.* On QNX 8.0, TimeLens Ω lets an actuator install a verified conditional continuation, survive real `SIGKILL` of its upstream planner and vision processes, detect vision silence locally, resolve contact with tactile probing, and finish safely—with full `.kev` kernel receipts.  
**Category:** Developer Tooling & Host Tools (built on QNX 8.0 Microkernel Architecture)  
**Bonus Prizes Targeted:** Best Use of QNX-specific Technologies · Best Codelab / Tutorial (`docs/codelab.md`)  

---

## Inspiration

In autonomous robotics, meeting thread deadlines is necessary—not sufficient. In our preserved **TimeLens v1** baseline on QNX 8.0, **all 744 measured vision jobs met their 75 ms deadline and all 884 control ticks met their 40 ms deadline, yet the gripper still missed by 47.12 mm** because delayed frames were combined with current poses or retimestamped caches.

Even worse: what happens when the upstream planner, GPU vision node, or asynchronous VLA crashes mid-maneuver? Traditional command streams stall immediately, and conventional safe-stop fallbacks abandon useful work—especially when upstream fails *before* vision resolves a physical branch.

**TimeLens Ω** elevates the actuator boundary from a passive command receiver into a **Physical Continuation Kernel** on QNX 8.0:

> **Install executable futures. Preserve them through failure.**

---

## What It Does

TimeLens Ω adds a complete, formally verified, zero-allocation **Proof-Carrying Physical Continuation** stack directly atop the intact **TimeLens v1** (`tag: v1-baseline`) QNX 8.0 substrate:

1. **Three-Operation QNX 8.0 Continuation Resource Manager (`qnx/tl_omega_actuator_rm.c`)**  
   Exposes `tl_install()`, `tl_observe()`, and `tl_inspect()` over QNX `devctl()` on `/dev/timelens/omega` without kernel patches, hardened with `procmgr_ability()` and `procmgr_timer_tolerance(0)`. A dedicated `SCHED_FIFO` priority-60 local executor thread (`4,424 B` zero-allocation C11 state) runs deterministically at 10 ms independently of all upstream processes, with `ClockCycles()` profiling (`p50 = 9.71 µs` for `tl_execute_tick`, `p50 = 81.57 µs` for `tl_install` on QEMU 4-core SMP TCG) and `TraceEvent(_NTO_TRACE_INSERTSUSEREVENT)` kernel trace markers.

2. **Real QNX 8.0 Five-Act《Kill the Brain》& `.kev` Causal Receipts (`results/omega/qnx-target/`)**  
   Cross-compiled with **QNX SDP 8.0 `qcc 12.2.0`** and executed live on **QNX Neutrino 8.0.0 (`procnto-smp-instr`)** across 6 native binaries (`tl_omega_actuator_rm`, `tl_omega_brain`, `tl_omega_vision`, `tl_omega_tactile`, `tl_omega_director`, `test_omega_core_qnx` — **79/79 assertions PASS natively on target**):
   - **Act 1 (Nominal + Adversarial Reject + Live Control)**: Rejects an adversarial proposal with zero loss of guaranteed options; live `tl_omega_tactile --vision-timeout-ms 160` confirms `sent_vis_false=0` while vision is healthy; completes `NOMINAL SEATED_HOLD` (`929 ms`, `0` violations).
   - **Act 2 (Move the Deadline)**: Under `48 ms` compute delay (`> 18 ms` fast prefix), joint admission selects `PRIM_APPROACH_ELASTIC` (`55 ms` configured deadline, `+7 ms` slack) -> `NOMINAL SEATED_HOLD` (`1,324 ms`, `0` violations).
   - **Act 3 (Act to Decide)**: Vision withdrawn completely -> local tactile monitor detects `160 ms` live `CLOCK_MONOTONIC` silence, triggers the Z3/Farkas-certified `ELASTIC -> TACTILE_PROBE` edge, classifies simulated chamfer contact locally with zero vision frames -> `NOMINAL SEATED_HOLD` (`1,831 ms`, `0` violations).
   - **Act 4 (Kill the Brain — `.kev` Verified)**: Real `SIGKILL` (`kill -9`) destroys BOTH `tl_omega_brain` (`PROCDESTROY @ 468.625 ms`) and `tl_omega_vision` (`PROCDESTROY @ 469.959 ms`) directly in our **207,247-line, 0-drop `.kev` capture**. The local executor survives across **253 uninterrupted post-kill ticks**, resolves contact locally, and lands in `NOMINAL SEATED_HOLD` (`1,792 ms`, `0` violations). Under total silence (`Act 4b`), the omission spine executes `DECEL_BRAKE -> SAFE_RETRACT -> SAFE_HOLD` (`0` violations).
   - **Act 5 (Nested Contracts & Honest Negative Control)**: Observable shock inside guarded zone $G \setminus N$ triggers one-shot `DEGRADED` recovery (`0` violations); severe shock outside $G$ latches emergency `UNASSURED` (`local_autonomy_ns = 0`); truly unobservable 18 mm fixture slip (`Act 5c`) honestly exposes physical rim contact (`17` full-episode violations, peak `90.64 N`, `26/26` post-loss ticks latched in emergency reflex).

3. **Three-Layer Formal Verification Stack (Z3 5.5.0 + Verus 48/48 + Rust↔C11 350k Differential)**
   - **Offline Z3 5.5.0 SMT & Farkas Compiler (`compiler/`)**: Verifies nested safety across 12 primitives, 9/9 20 ms delayed switching-delay abstraction (`W_ext`) proofs, **85/432** transitions (with 0 uncleared timeout transitions into insertion), a genuine non-diagonal integer-scaled ($D=1024$) Farkas witness (`PRIM_APPROACH_ELASTIC -> PRIM_TACTILE_PROBE`), and an arity-3 minimal incompatible world hyperedge (`unsat + minimal`).
   - **Verus `0.2026.12.13` (`rust/tl_omega_core/verus/tl_omega_proofs.rs`)**: **`48 verified, 0 errors`, `0 admit()`, `0 assume()`** across six core abstract mathematical theorems (polytope containment, Farkas soundness, omission closure, transactional install, three-valued provenance guard, dual-arm refinement).
   - **`#![no_std]` Rust ↔ C11 Differential (`rust/tl_omega_core/`)**: **350,000 test cases / 1,500,000 comparisons** across 12 checker functions against compiled C11 `tl_omega.dll` (`C9BAFBF7...7B4C845`) with **0 mismatches (100.00%)**.

4. **14,400-Episode 9-Way Fair Ablation + Gen-2 Dual-Arm Physical Commitments (`experiments/`)**
   - Compares `omega_full` against `timelens_v1`, `timelens_v1_cmd_buffer`, `strong_simplex`, `precomputed_funnel`, AND equal-SipHash-authentication **`precomputed_funnel_auth`** across 8 regimes × 200 paired seeds (`14,400` runs).
   - **Decisive Pre-Branch Kill Result**: When upstream vision + planner crash at `10–30 ms` before the first `48 ms` vision frame arrives, **every non-tactile baseline—including equal-auth `precomputed_funnel_auth`—achieves `0 / 139` completions**, while **`omega_full` automatically detects 150 ms vision silence, probes locally, and completes `139 / 139` safe insertions with `0 / 200` violations** (sampled min productive motion `1,310 ms` vs `110 ms` Funnel* and `10 ms` v1).
   - **Dual-Arm Simultaneous `SIGKILL`**: On live QNX 8.0 (`200,763`-line `.kev`, `0` drops, `498` post-kill ticks), two independent executors reject encroaching replacements (`8192 = TL_V_COMMITMENT_REFINE`) and finish with `100.0 mm` center separation (`30.0 mm` dynamically verified certified envelope gap, `0` collisions). Across 200 host paired seeds, `omega_dual_arm_commitments` achieves `0/200` collisions (`100/200` conservatively dispatched, `800/800` encroach & `800/800` spoof rejected) vs `11/200` uncoordinated collisions.

5. **Interactive 5-View Future-Branch-Tree Workbench & 12-Tool MCP Debugger (`host/`)**
   - Zero-dependency offline HTML Workbench (`host/workbench_omega.html`, **13/13 headless Chromium checks PASS** across desktop & mobile on all 5 views) alongside preserved v1 `host/workbench.html` (**92/92 JS checks PASS**), Tier-0 `_RESMGR_FLAG_BEFORE` interposer (`qnx/tl_interposer.c`), and 12-tool JSON-RPC 2.0 MCP server (`host/timelens_mcp.py`, **22/22 tests PASS**, strictly enforcing `rt_control_loop_ai: false`).

---

## Scientific Honesty & Explicitly Verified Boundaries

We underwent three independent zero-history adversarial audits and keep every limitation explicit in [docs/claims-and-evidence.md](docs/claims-and-evidence.md):
- **Conditional Geometric Proofs vs. Closed-Loop Physics**: Z3 proves geometric contract containment under declared polytopes and `W_ext`; Verus `48/48` proves abstract mathematical lemmas under explicit premises (not an end-to-end C11 binary refinement proof). Closed-loop plant dynamics are validated empirically in host Monte Carlo and live QNX runs.
- **Simulated Contact & Lab Credentials**: Vision ROI, tactile compliance forces, and dual-arm kinematics run in a deterministic closed-loop physics simulator inside `tl_omega_actuator_rm`; one-way SipHash-2-4 PRF subkeys are lab integrity keys in single-user root (`0600` device), not physical robot sensors or hardware-backed OS PKI.
- **Explicit Availability Tradeoffs & Negative Control**: In early free-air `guarded_shock_G`, `omega_full` conservatively aborts (`200/200 DEGRADED`, `0` violations) while simpler trackers finish; Dual-Arm trades `50%` dispatch availability for `0/200` collisions; `unmodeled_slip` honestly fails across all 9 methods (`17` violations / `90.64 N` peak on QNX live, latched `UNASSURED`).
- **Empirical QEMU Timings**: All `ClockCycles()` numbers are empirical QEMU 4-core SMP TCG distributions around the C11 functions only—not hardware WCET certificates.

---

## Built With

C11 · QNX SDP 8.0 (`qcc 12.2.0`, `procnto-smp-instr`, Resource Managers, `devctl`, `_RESMGR_FLAG_BEFORE`, 3-IOV `MsgSendv`, `procmgr_ability`, `procmgr_timer_tolerance`, `shm_open`, `TraceEvent`, `tracelogger`, `traceprinter`, `ClockCycles`) · Z3 5.5.0 SMT · Verus `0.2026.12.13` · `#![no_std]` Rust (`cargo`) · QEMU x86_64 · Python 3 · Model Context Protocol (JSON-RPC 2.0) · Zero-Dependency HTML5 / SVG / Canvas
