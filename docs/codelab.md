# Codelab: When Every QNX 8.0 Deadline Is Green — Tracing Temporal Provenance, Resource Managers, `_RESMGR_FLAG_BEFORE`, and `.kev` Kernel Traces

> **Target audience:** QNX 8.0 / robotics / embedded developers  
> **Time required:** 15–20 minutes  
> **What you will build and verify:**  
> 1. A zero-allocation 64-byte C11 temporal-provenance semilattice (`src/timelens.c`) + executable counterexamples of broken merge laws.  
> 2. Seven cooperating real-time QNX 8.0 processes (`tl_pose_rm`, `tl_actuator_rm`, `tl_pose_pub`, `tl_cache_relay`, `tl_vision_node`, `tl_controller`, `tl_exporter`) using QNX Resource Managers, `devctl()`, 3-IOV `MsgSendv()`, `SCHED_FIFO` running-priority elevations, `procmgr_ability()`, and a wait-free SPSC shared-memory ring.  
> 3. QNX-exclusive **Tier-0 transparent pathspace interposition (`_RESMGR_FLAG_BEFORE`)** guarding an unmodified legacy POSIX binary (`tl_legacy_ctrl`, zero `timelens.h` includes).  
> 4. Real `tracelogger` `.kev` kernel capture reconciled with application action logs via `traceprinter` + `host/parse_kev.py`, visualized in a zero-dependency 4-view HTML Workbench and inspected via an AI coding agent over `host/timelens_mcp.py`.

---

## Prerequisites

- **Host tools (Part 1 & 4):** C11 compiler (`cc`/`gcc`), `make`, Python 3.10+ (standard library only), Node.js (for JS logic test).
- **QNX 8.0 tools (Part 2 & 3):** Licensed **QNX SDP 8.0** (free non-commercial *QNX Everywhere* license works), `qcc`, `mkqnximage`, `traceprinter`, and **QEMU** (`qemu-system-x86_64`).

---

## Part 1 — Build the C11 Core & Disprove a Broken Merge Design (3 min)

Every real-time sensor fusion pipeline carries two distinct clocks that ordinary message headers blur together:
- **Observation support `[obs_min_ns, obs_max_ns]`**: when physical sensors *actually observed the world* (immutable through caches and predictions).
- **State validity `[state_min_ns, state_max_ns]`**: the world instant that a derived state *represents* (updated only by checked `tl_interpolate()` or `tl_predict()`).

Build the C11 library, run all **11 test groups (1,200,329 assertions)**, and execute the 5 counterexamples preserved from an earlier naive token design:

```sh
make all
make test
make audit-proposal
```

Expected counterexample output from `make audit-proposal`:

```text
COMMUTATIVITY equal=false ab.calib=3 ba.calib=19
IDEMPOTENCE equal=false input.hop=10 output.hop=11
ASSOCIATIVITY equal=false lhs.hop=12 rhs.hop=11
UNSUPPORTED_SCHEMA input=99 output=1 unverified=false
HOP_OVERFLOW input=65535 output=0
```

**Why this matters:** A bitmask like `1u << (calib & 15)` collides calibration version `3` with version `19`, and mutating a hop counter inside a join breaks idempotence and associativity. `src/timelens.c` fixes both by storing full 32-bit `calib_id`s with a canonical conflict top (`0` + `TL_F_CALIB_CONFLICT`) and keeping `tl_join()` pure, commutative, associative, and idempotent in exactly **64 bytes** (`_Static_assert(sizeof(tl_token) == 64)`).

Optional: run a fast 10-trial host closed-loop sweep (leaving the included 200-seed / 4,000-run evaluation intact):

```sh
python3 host/experiments.py --trials 10 --output results/codelab
```

---

## Part 2 — Cross-Compile & Boot QNX 8.0 in QEMU (5 min)

### Step 2.1: Activate QNX SDP 8.0 and Cross-Compile All 7 Target Binaries

```sh
# Linux / Git Bash:
source ~/qnx800/qnxsdp-env.sh
# Windows cmd.exe:
# call C:\Users\<you>\qnx800\qnxsdp-env.bat

sh tools/qnx-preflight.sh
make -C qnx native qnx-motion qnx-system QNX_VARIANT=gcc_ntox86_64
```

This compiles seven native QNX 8.0 x86_64 ELF binaries with zero warnings:
1. `qnx/timelens_native` — 3-IOV `MsgSendv`/`MsgReceivev` 10-case acceptance & unblock-cancellation suite.
2. `qnx/motion_replay_qnx` — Portable C closed-loop runner for cross-language verification on target.
3. `qnx/tl_pose_rm` — QNX Resource Manager serving `/dev/timelens/pose` (`DCMD_TL_POSE_PUBLISH`, `DCMD_TL_POSE_INTERP`, `DCMD_TL_POSE_LATEST`).
4. `qnx/tl_actuator_rm` — QNX Resource Manager serving `/dev/timelens/actuator` + Wait-Free SPSC POSIX shared memory ring (`/dev/shmem/timelens_evidence_ring`).
5. `qnx/tl_interposer` — QNX-exclusive `_RESMGR_FLAG_BEFORE` Tier-0 transparent pathspace interposer.
6. `qnx/tl_legacy_ctrl` — Standard POSIX controller (**0 `#include "timelens.h"`**) for zero-code-change interposition.
7. `qnx/tl_pipeline` — Multi-role real-time process (`relay`, `posepub`, `vision`, `controller`, `exporter`).

### Step 2.2: Generate & Boot a QNX 8.0 x86_64 QEMU Image (`procnto-smp-instr`)

Create a VM directory outside the repo and build an instrumented QNX 8.0 image (which includes `procnto-smp-instr` and `/system/bin/tracelogger` by default):

```sh
mkdir -p ../qnx-vm && cd ../qnx-vm
mkqnximage --type=qemu --arch=x86_64 --cpu=4 --ram=1G \
  --hostname=timelens-qnx8 --ssh-ident=~/.ssh/id_ed25519.pub --noprompt --build
```

Boot the 4-core SMP QNX 8.0 target in QEMU with SSH port forwarding (`2222 -> 22`):

```sh
qemu-system-x86_64 -accel tcg,thread=multi -cpu max -smp 4 -m 1G \
  -kernel output/ifs.bin -drive file=output/disk-qemu.vmdk,if=ide,id=drv0 \
  -netdev user,id=net0,hostfwd=tcp:127.0.0.1:2222-:22 \
  -device virtio-net-pci,netdev=net0,csum=off,gso=off,guest_csum=off,guest_tso4=off,guest_tso6=off \
  -nographic -serial mon:stdio
```

> **Windows / TCG tip:** If OpenSSH reports `Corrupted MAC on input` under QEMU TCG, pass `-o Ciphers=aes128-ctr -o MACs=hmac-sha2-256` to `ssh` and `scp`. For Linux hosts with KVM, replace `-accel tcg,thread=multi` with `-enable-kvm -cpu host`.

Verify you are on real QNX 8.0:

```sh
ssh -p 2222 root@127.0.0.1 "uname -a; pidin info"
```

---

## Part 3 — Run the 7-Process Pipeline, `_RESMGR_FLAG_BEFORE`, & Capture `.kev` Traces (7 min)

### Step 3.1: Deploy & Run the Full Multi-Process QNX Suite

Copy the compiled binaries and target runner script to `/data/timelens` on QNX 8.0:

```sh
ssh -p 2222 root@127.0.0.1 "mkdir -p /data/timelens/tapes"
scp -P 2222 qnx/timelens_native qnx/motion_replay_qnx qnx/tl_* qnx/run_qnx_target_suite.sh \
    root@127.0.0.1:/data/timelens/
scp -P 2222 results/input-tapes/*.csv root@127.0.0.1:/data/timelens/tapes/
ssh -p 2222 root@127.0.0.1 "chmod +x /data/timelens/tl_* /data/timelens/timelens_native /data/timelens/motion_replay_qnx /data/timelens/run_qnx_target_suite.sh"
```

Run the 7-process real-time closed-loop suite + Tier-0 `_RESMGR_FLAG_BEFORE` proof + dual `tracelogger` `.kev` captures:

```sh
ssh -p 2222 root@127.0.0.1 "/data/timelens/run_qnx_target_suite.sh /data/timelens"
```

### Step 3.2: What Just Happened Inside the QNX 8.0 Microkernel

1. **Two hardened QNX Resource Managers** (`tl_actuator_rm` at Prio 60 `SCHED_FIFO`, `tl_pose_rm` at Prio 55 `SCHED_FIFO`) bound `/dev/timelens/actuator` and `/dev/timelens/pose`, opted out of timer coalescing (`procmgr_timer_tolerance`), and dropped unnecessary root abilities (`procmgr_ability_rc=0`).
2. **Running-Priority Elevations Consistent with QNX IPC Priority Inheritance**: When Prio-50 `tl_controller` pulled 3-IOV frames via `MsgSendv()` from Prio-40 `tl_cache_relay` or sent `devctl()` to `tl_pose_rm`/`tl_actuator_rm`, `THRUNNING` server priorities elevated to match callers (`tl_cache_relay: 45 → 50`, `tl_pose_rm: 50 → 55`, `tl_actuator_rm: 45 → 50 → 55`).
3. **All 744 measured vision jobs (`0 / 744` misses, max `66.428 ms < 75 ms`, 0 overwritten) and all 884 control ticks (`0 / 884` misses; 2 QEMU VM stalls disclosed) met their deadlines — yet `clean/latest_pose` still missed by `47.12 mm` and `cache_retimestamp/header_alignment` missed by `351.06 mm`!** TimeLens hit at `2.84 mm` on clean data, inhibited stale cache (seq #38 captured directly in `.kev`) & v3/v19 calibration split-brain, and honestly exposed its boundary on `unmodeled_slip` (`30.08 mm` miss with `PASS` metadata).
4. **Zero-drop asynchronous telemetry**: Prio-60 `tl_actuator_rm` wrote 884 evidence records lock-freely into `/dev/shmem/timelens_evidence_ring` while Prio-10 `tl_exporter` drained `884 / 884` (`0` drops).
5. **QNX-exclusive `_RESMGR_FLAG_BEFORE` Tier-0 interposition**: `tl_interposer` opened `/dev/timelens/actuator` first, then mounted *in front of* the exact same pathname using `_RESMGR_FLAG_BEFORE`. Unmodified `tl_legacy_ctrl` (0 `timelens.h` includes, unchanged SHA-256) ran normally while `tl_interposer` clamped `9.50 m/s` overspeed, safe-braked `NaN` and inter-write gaps (next-write check, not an independent timer watchdog), propagated any downstream write errors without advancing delivered state, and honestly labeled every receipt `TIER0_IO_ENVELOPE_ONLY / internal_compute_verified=false`.

### Step 3.3: Run the Native 3-IOV IPC Acceptance Suite & Motion Replay Check

```sh
# 10-case native IPC acceptance suite (under low-priority tracelogger)
ssh -p 2222 root@127.0.0.1 "cd /data/timelens && \
  on -p 60f ./timelens_native --server 0 </dev/null >/dev/null 2>native-server.log & SP=\$!; sleep 1; \
  on -p 10r tracelogger -n 0 -s 3 -w -f /data/timelens/timelens-native.kev </dev/null >/dev/null 2>&1 & TP=\$!; sleep 1; \
  on -p 60f ./timelens_native --client suite > native-smoke.jsonl; echo RC=\$?; \
  wait \$TP; kill -TERM \$SP; wait \$SP"

# Cross-language verification on QNX 8.0 across all 5 exogenous tapes (seed 10000)
ssh -p 2222 root@127.0.0.1 "cd /data/timelens && for sc in clean cache_retimestamp calibration_mix unknown_lineage unmodeled_slip; do ./motion_replay_qnx tapes/\${sc}.csv --scenario \$sc --seed 10000; done"
```

---

## Part 4 — Reconcile `.kev` Kernel Traces, Open the Workbench, & Debug with MCP (5 min)

### Step 4.1: Pull `.kev` Traces, Decode with `traceprinter`, and Build the Workbench

```sh
scp -P 2222 root@127.0.0.1:/data/timelens/*.jsonl root@127.0.0.1:/data/timelens/*.kev \
    root@127.0.0.1:/data/timelens/*.log root@127.0.0.1:/data/timelens/*.txt results/qnx-target/
scp -P 2222 root@127.0.0.1:/data/timelens/qnx-live-traces/*.jsonl results/qnx-target/qnx-live-traces/

traceprinter -f results/qnx-target/timelens-pipeline-cache.kev -o results/qnx-target/timelens-pipeline-cache.trace.txt
traceprinter -f results/qnx-target/tier0-interposer.kev -o results/qnx-target/tier0-interposer.trace.txt
traceprinter -f results/qnx-target/timelens-native.kev -o results/qnx-target/timelens-native.trace.txt

python3 host/parse_kev.py
python3 host/build_workbench.py
```

Open `host/workbench.html` directly in your browser and step through all 4 views:
- **01 · Closed-Loop Action Lab** — compare baselines, scrub `t = 0..3 s`, inspect the pinned `t = 1.500 s` witness and live QNX 8.0 target receipt strip.
- **02 · QNX 8.0 Kernel Trace (`.kev`) & Priority Inheritance** — inspect the microkernel swimlane, 0-drop 88,696-line trace reconciliation (`73/73 = 100%` coverage including seq #38 rejected close), and `THRUNNING` server priority elevations.
- **03 · Tier-0 (`_RESMGR_FLAG_BEFORE`) & Native IPC** — verify the unmodified legacy binary SHA-256 and 10/10 `timelens_native` acceptance table.
- **04 · Agentic MCP Debugger & Counterfactual Lab** — interactively sweep observation age, pose skew, calibration epochs, and unverified flags.

### Step 4.2: Connect an AI Coding Agent via `timelens-mcp` (Zero AI in the RT Path)

Add `timelens-mcp` to Claude Code, Cursor, Antigravity, or Codex (`command: "python3"`, `args: ["host/timelens_mcp.py"]`), or test directly from the terminal:

```sh
python3 tests/test_mcp.py
python3 host/timelens_mcp.py --tool timelens_inspect_action \
  --args '{"scenario":"cache_retimestamp","method":"timelens","source":"qnx_live"}'
python3 host/timelens_mcp.py --tool timelens_correlate_kev \
  --args '{"trace":"pipeline_cache"}'
```

Notice the strict separation enforced in every MCP payload (`"rt_control_loop_ai": false`): QNX's real-time control loop stays 100% deterministic C11 (`p50 = 4.32 µs`), while the AI agent reasons over verified `.kev` traces and 64-byte tokens offline to isolate root causes and test counterfactual policy fixes.

---

## Key Takeaways & Honest Limits

1. **Scheduling deadlines ≠ temporal correctness:** All 744 real QNX vision jobs finished under 75 ms, yet misaligned poses and rewritten cache headers still produced 33–326 mm grasping errors.
2. **Tier-0 vs. Tier-1 is a clean architectural split:** QNX `_RESMGR_FLAG_BEFORE` transparently protects legacy binaries with zero recompilation at the I/O envelope; full causal provenance across caches and calibration epochs requires Tier-1 64-byte token propagation.
3. **Metadata validity ≠ physical truth:** In `unmodeled_slip`, both host simulation and live QNX 8.0 execution pass every temporal check and still miss by 30 mm when an unobserved physical jump breaks the motion model. Keeping that negative control visible is essential for trustworthy robotics tooling.
