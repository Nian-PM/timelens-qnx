# QNX 8.0 Native Integration & Multi-Process Microkernel System

> **TimeLens Ω QNX 8.0 Suite (`2026-12-15`, Post-Audit v3)**: Alongside the preserved `v1-baseline` 7-process pipeline below, TimeLens Ω adds 6 native QNX 8.0 binaries (`tl_omega_actuator_rm`, `tl_omega_brain`, `tl_omega_vision`, `tl_omega_tactile`, `tl_omega_director`, `test_omega_core_qnx`, built via `make -C qnx omega` / `make -C qnx qnx-omega`) and `run_omega_qnx_suite.sh`, verified live on `QNX timelens-qnx8 8.0.0 x86_64` (`procnto-smp-instr`) across **79/79** native core assertions (`qcc 12.2.0 -Werror`), all 8 Five-Act《Kill the Brain》runs with automatic 160 ms `CLOCK_MONOTONIC` vision-silence detection (`omega-act4-kill-brain.kev`: `207,247` lines, `0` drops, `253` post-kill ticks), and Dual-Arm simultaneous `SIGKILL` (`omega-dual-arm.kev`: `200,763` lines, `0` drops, `498` post-kill ticks, `30.0 mm` certified envelope gap, `0` collisions). Receipts live under `results/omega/qnx-target/`; see `../docs/claims-and-evidence.md`.

**Preserved `v1-baseline` delivery status, 2026-12-15: VERIFIED on genuine QNX SDP 8.0 (`qcc 12.2.0, gcc_ntox86_64`) and QNX Neutrino 8.0.0 (`procnto-smp-instr`, QEMU x86_64).** All 7 QNX ELF binaries compiled with zero warnings and executed on target with real `tracelogger` `.kev` captures and `traceprinter` reconciliation archived in `results/qnx-target/`.

### Summary of Verified QNX 8.0 Target Executables

| Executable | QNX 8.0 Capabilities Exercised | Verified Target Result (`results/qnx-target/`) |
|---|---|---|
| `tl_pose_rm` | Resource Manager (`/dev/timelens/pose`), `devctl`, `tl_interpolate()`, `procmgr_ability()` (`rc=0`), `TraceEvent` | Served 738 interpolations + 160 latest queries; `THRUNNING` priorities `[50 → 55]` consistent with QNX IPC priority inheritance |
| `tl_actuator_rm` | Resource Manager (`/dev/timelens/actuator`), `devctl` + POSIX `write`, `ClockCycles()`, Wait-Free SPSC `shm_open` ring, `procmgr_ability()` (`rc=0`) | 884 evals (`p50 4.32 µs`, `min 1.75 µs`), `884/884` SHM exports (`0` drops), `THRUNNING` priorities `[45 → 50 → 55]` |
| `tl_interposer` + `tl_legacy_ctrl` | QNX-exclusive `resmgr_attach(..., _RESMGR_FLAG_BEFORE)` transparent pathspace interposition on unmodified legacy POSIX binary (`0 #include "timelens.h"`) | Identical legacy SHA-256 (`c30dd4c9...c8f7`), 8/8 writes intercepted (4 pass, 2 clamped, 2 safe-braked), downstream write failures propagated, next-write gap check, 8 `.kev` markers; honestly labeled `TIER0_IO_ENVELOPE_ONLY / internal_compute_verified=false` |
| `tl_pipeline` | 5 separate `SCHED_FIFO`/`SCHED_RR` processes (`relay`, `posepub`, `vision`, `controller`, `exporter`), `name_attach`, 3-IOV `MsgSendv`/`MsgReceivev`, `THRUNNING` `[45 → 50]` on relay | 12 live closed-loop episodes, **0/744 vision misses** (max `66.428 ms < 75 ms`, 0 overwritten), **0/884 control misses** (2 VM stalls disclosed), **73/73 (100%)** `.kev` application tick coverage including seq #38 rejected close (`0` buffer drops across 88,696 lines) |
| `timelens_native` | Two-process 3-IOV `MsgSendv`/`MsgReceivev`, `TimerTimeout(TIMER_ABSTIME)`, `_PULSE_CODE_UNBLOCK`, `MsgCurrent()`, replay protection | **10/10 PASS** (exit 0), 50 ms delay rejected expired (`0` commits), `6/6 (100%)` staged IDs reconciled in `timelens-native.kev` |
| `motion_replay_qnx` | Portable C11 closed-loop logical-time runner compiled with `qcc` | **20/20** scenario/method cells on QNX (`build_target="qnx"`), discrete match 100%, max numeric diff **`≤ 4.45e-13 mm`** vs Python |

Build all QNX 8.0 target executables from the repository root after activating `qnxsdp-env.sh` / `qnxsdp-env.bat`:

```sh
sh tools/qnx-preflight.sh
make -C qnx native qnx-motion qnx-system QNX_VARIANT=gcc_ntox86_64
```

Run the complete 6-process live suite + Tier-0 `_RESMGR_FLAG_BEFORE` proof + `.kev` captures on target:

```sh
/data/timelens/run_qnx_target_suite.sh /data/timelens
```

---

## Original Component Documentation & API Reference

The portable protocol code compiled with the repository's real C core and passed 22 checks under AddressSanitizer and UndefinedBehaviorSanitizer. LeakSanitizer was disabled because this execution environment runs under ptrace; the first run reported that tooling limitation. These checks exercise metadata scenarios, expiry boundaries, command validation, and integer limits. They do not exercise QNX APIs.

An additional, independently implemented C motion runner is now available. Its **20 scenario/method cells (five scenarios, four methods, seed 10000)** passed a host comparison against the Python model: discrete decisions, counts, and reason maps matched, and the maximum differences in pick error, recovery error, and commanded acceleration were all **0.0** in this run. This is a numerical/model check; the QNX build and execution of that runner are still pending.

## Run the complete numeric motion model in C

There are two distinct executables:

| Executable | What it exercises | Current validation |
| --- | --- | --- |
| `motion_replay_host` / `motion_replay_qnx` | Four independently integrated picking axes, actual numeric observations, temporal metadata checks, braking, recovery, and scoring | Host C and Python equivalence passed; QNX execution pending |
| `timelens_native` | Separate QNX processes, native IPC, cancellation, expiry, trace events, and a synthetic admission counter | Source reviewed; QNX compilation and execution pending |

`motion_replay.c` reads the 15-column files in `results/input-tapes/`. They contain external sensor observations, camera/pose values, timestamps, and scoring truth. They contain **no recorded picking-axis positions, velocity commands, or acceptance decisions**. Each of the four methods starts at `x = 0.08 m, v = 0`, evaluates the observation, and integrates its own plant in 2 ms logical steps. The `observation` type passed to the controller has no truth field; truth enters the scoring function only.

The modeled comparison is `latest_pose`, conventional `header_alignment`, rejection-only `gate_only`, and `timelens`. The executable computes the same 8 mm picking criterion at 1.5 s and recovery criterion at 2.75 s as the Python model, before integrating to the next tick. Rejected input commands a limited deceleration; recovery requires three strictly increasing, valid frame sequences. Equal sequences do not count as three separate frames.

Build and validate on a host, from the repository root:

```sh
ASAN_OPTIONS=detect_leaks=0 make -C qnx host-motion-check
```

The leak-detection exception is specific to the recorded ptrace limitation; ordinary hosts may omit `ASAN_OPTIONS`. The command builds with ASan/UBSan and runs `compare_motion.py`. It checks input SHA-256 identities and the fixed C model contract against the input manifest before comparing all 20 cells. The result is written to `results/c-motion-validation.json`. This does not compare every per-tick trace point; it compares outcomes, all acceptance/rejection counts, reason maps, and three numeric summary fields after executing 30,020 independent controller steps.

Build the same C motion runner with the installed QNX compiler:

```sh
make -C qnx qnx-motion QNX_VARIANT=gcc_ntox86_64
```

Copy `motion_replay_qnx` and the CSV files to the QNX target, record `uname -a`, and run, for example:

```sh
./motion_replay_qnx clean.csv --scenario clean --seed 10000
./motion_replay_qnx cache_retimestamp.csv --scenario cache_retimestamp --seed 10000
./motion_replay_qnx calibration_mix.csv --scenario calibration_mix --seed 10000
./motion_replay_qnx unknown_lineage.csv --scenario unknown_lineage --seed 10000
./motion_replay_qnx unmodeled_slip.csv --scenario unmodeled_slip --seed 10000
```

Each invocation emits four JSON lines, one per method. `--seed` records the tape's seed label; the runner does not generate new randomness. Add `--trace fresh-output.csv` for a full trace of all four actuators; output uses exclusive creation, so select a new filename. A QNX build labels its `build_target` as `qnx`, while `logical_time` remains true and `scheduler_measured` remains false. Running this computation on QNX demonstrates an actual QNX process, but it still does not establish native multi-process scheduling performance or robot contact accuracy.

The model parameters are intentionally **fixed**, not a general configuration loader. Run `--describe-model` to obtain the compiled constants. If `host/experiments.py`'s `CONFIG` changes, update the C constants, regenerate the external input tapes and Python references, rebuild, and rerun the comparison. A mismatched contract is an error; do not relabel an older C model as a newer experiment. Camera sampling and perception completion times are provided by the tape, and their scheduler deadlines are not reconstructed or measured by this runner.

## What is implemented

`native.c` runs as either of two separate processes. A synthetic producer sends three IOV segments—48-byte versioned envelope, 64-byte TimeLens token, and a 24-byte command—to a named QNX channel. The server stages one request until its stated execution time, checks the current policy and absolute expiry again, and replies with its decision. An accepted request increments an in-memory **simulated admission counter**. No motor, gripper, or real sensor is connected.

The source includes:

- `name_attach()` / `name_open()` discovery and actual `MsgSendv()` / `MsgReceivev()` calls.
- Exact incoming message-length checks using `srcmsglen`, `msglen`, and `dstmsglen`; header schema and payload validation.
- A bounded queue of one request; additional concurrent requests receive `EBUSY`. Sixteen connected-client replay watermarks are supported.
- Absolute monotonic timeouts for both SEND and REPLY states, immediately followed by `MsgSendv()`.
- Disconnect and unblock-pulse handling. The unblock path drops pending work before releasing the client; the regular dequeue path also checks `_NTO_MI_UNBLOCK_REQ`.
- Monotonic action expiry checks at reception and after evaluation; duplicate or decreasing request IDs are rejected within a connection.
- `MsgCurrent()` when resuming a queued request so the thread's priority association can follow the request being serviced.
- User trace events for receipt, cancellation, decision, simulated admission, and failed reply; `ClockCycles()` samples around the core evaluator only.

The message type is a private type greater than `_IO_MAX`. There is no invented globally assigned `_IOMGR_TIMELENS` identifier and no attempt to append bytes to arbitrary `write()` protocols. The transport uses normal QNX message copying; IOV avoids building an additional contiguous application buffer.

## Build

For the portable checks on a development machine:

```sh
cd qnx
make host-check
```

If the host specifically reports LeakSanitizer/ptrace incompatibility, retain ASan/UBSan and disable only leak detection:

```sh
ASAN_OPTIONS=detect_leaks=0 make host-check
```

For the native executable, first activate the installed QNX SDP 8 environment on a supported development host. Then:

```sh
cd qnx
make native QNX_VARIANT=gcc_ntox86_64
```

Before building, `sh tools/qnx-preflight.sh` from the repository root provides a read-only prerequisite inventory. Its exit mask is `1` for missing `qcc`, `2` for an invalid/unset `QNX_HOST`, `4` for an invalid target tree or missing genuine `sys/neutrino.h`, `8` for an unsupported/unknown host family or CPU, and `16` for missing `make`. A zero result means the paths and tools exist; licensing, compilation, target connectivity, and runtime behavior remain unverified. It creates no headers and installs nothing.

For an AArch64 target, use the installed toolchain's matching variant, commonly `gcc_ntoaarch64le`; confirm it with `qcc -V`. The executable architecture must match the target image. The native compile intentionally fails on a non-QNX compiler instead of silently compiling a shim.

QNX SDP 8.0.6 officially lists Windows 11, Ubuntu Desktop 22.04/24.04 LTS, and RHEL 9 development hosts; ARM hosts and macOS are unsupported. For the user's hardware, the Intel Windows machine is the straightforward build host. The M2 Pro can still run the browser workbench and host-side portable code, or act as a remote editor for the supported host. Selecting an AArch64 **target** does not make an Apple Silicon **host** officially supported. [QNX 8.0.6 release notes](https://qnx.com/developers/docs/relnotes8.0/com.qnx.doc.release_notes/topic/8.0.6_prod_release_notes/8.0.6_rn.html)

## Run on a real QNX 8 target

Copy the built executable to the target using the configured QNX development connection. Record the OS/image version and build revision before starting. Use two target terminals.

Terminal 1:

```sh
uname -a
./timelens_native --server 0
```

Terminal 2:

```sh
./timelens_native --client suite > native-smoke.jsonl
```

The server may need the public-channel ability and permission for its pathname. Configure these through the target's existing security policy; do not disable policy checks. The path is `/dev/name/local/timelens-smoke-v1`. This demo does not create a device resource manager or claim exclusive access to an actuator.

Expected acceptance criteria, **to be measured on the target**:

| Case | Required observation |
| --- | --- |
| `healthy` | One simulated admission; no rejection reasons; actual target-time error within 2 ms |
| `stale` | `TL_R_STALE`; no admission |
| `skew` | `TL_R_ALIGNMENT`; no admission |
| `calibration` | Version 3/19 conflict detected; no admission |
| `unverified` | `TL_R_UNVERIFIED`; no admission |
| `expired` | Absolute expiry rejection; no admission |
| `future` | Sample claimed available before observation; envelope rejection |
| `nan` | Nonfinite command rejected |
| replay | An already consumed request ID is rejected, even with freshly regenerated message contents |
| `cancel` | A 2 ms RPC timeout cancels work scheduled for 10 ms later; no admission for that request |

The suite returns nonzero if a required result is missing. An overloaded VM can reject `healthy` for target-time error or expiration. Preserve that result: it is an actual scheduling observation, not a reason to retimestamp the sample or widen a threshold after the fact.

To inspect queue delay separately, restart the server with a 50 ms artificial delay:

```sh
./timelens_native --server 50
```

Then send `healthy`. Its 12 ms action expiry must be rejected before simulated admission. The client intentionally returns nonzero because this is no longer a successful healthy test. Keep the JSON rejection and the server's final admission count. Delay is an explicit fault-injection parameter, not a pretend scheduling measurement.

## Collect native tracing evidence

With target permissions that allow tracing, start one collector before running the client:

```sh
tracelogger -n 0 -s 10 -w -f /tmp/timelens-native.kev
```

Run the client in another terminal during that ten-second capture window. The application inserts events only; the collector owns tracing start/stop. Copy the resulting file and JSON together, then inspect it in QNX System Profiler or with `traceprinter`. Event numbers are `_NTO_TRACE_USERFIRST + 20` through `+24`, with request ID and decision/error as data words. [TraceEvent](https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/t/traceevent.html) · [tracelogger](https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.utilities/topic/t/tracelogger.html)

A successful event-insertion return is not proof that a collector retained the event. Match client request IDs, server decisions, and trace events, and inspect trace loss/capture bounds before labeling evidence complete. The JSON's `trace_errors` reports insertion errors only.

`core_eval_cycles` excludes IPC, envelope validation, queueing, trace insertion, and device work. Convert using the recorded `cycles_per_sec`; also report that value and the target/VM configuration. A distribution of measured samples is not a proven WCET. QNX 8 requires cross-core cycle counters to be synchronized, so core affinity is not required simply to prevent a counter reversal. The x86 frequency calibration may vary across boots. [ClockCycles](https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/c/clockcycles.html)

## API corrections that matter

1. **QNX 8 receive identifiers use `rcvid_t`.** The source avoids `int` truncation and reads the unblock identifier through the pulse's long member. `MsgSendv()` returns `long`. [MsgReceivev](https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/m/msgreceivev.html) · [MsgSendv](https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/m/msgsendv.html) · [pulse structure](https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/p/_pulse.html)

2. **The first receiving IOV must fit an entire pulse.** A sender may use a small protocol-header segment, but mirroring an 8-byte `_io_msg` as the first receiving IOV is invalid when a larger pulse can arrive. This source has a compile-time pulse-capacity check and a 48-byte first receive segment.

   The application request is exactly `48 + 64 + 24 = 136` bytes. Additional `offsetof` assertions verify that the token starts at byte 48, the command at byte 112, and that the request has no trailing padding. The first receiving union reserves at least the header/pulse capacity, but `SETIOV` passes exactly 48 bytes for application messages; no pulse-sized gap is transmitted. This remains a local, same-ABI protocol.

   `_IO_CONNECT` is acknowledged before generic system-message rejection or application-envelope length checks. QNX 8's current `name_attach` example omits that branch, while its `MsgDeliverEvent` example still includes it; older documented GNS configurations require it. Supporting that no-action handshake avoids unnecessarily depending on a particular naming setup. This does not add cross-host clock synchronization or remote-protocol support. [QNX 8 connection example](https://qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/m/msgdeliverevent.html)

3. **`name_attach(NULL, ...)` creates an UNBLOCK channel.** A REPLY-blocked caller does not necessarily return independently when its timeout expires. The server must process the unblock request and reply/error; a stalled server can delay that. `TimerTimeout()` is therefore not a universal deadline guarantee. Its next relevant kernel call must immediately follow the timeout setup. [name_attach](https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/n/name_attach.html) · [TimerTimeout](https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/t/timertimeout.html)

4. **`MsgError(rcvid, -1)` is only for the unblock-pulse handler.** The regular dequeue check uses explicit `ECANCELED`. A timeout response and cancellation of an external effect are different events. [MsgError](https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/m/msgerror.html) · [MsgCurrent](https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/m/msgcurrent.html)

5. **Resource-manager control interfaces have namespaces and length contracts.** A future `/dev/timelens/...` resource manager can expose a bounded `devctl` command or an `_IO_MSG` handler. Use `_IOMGR_PRIVATE_BASE ... _IOMGR_PRIVATE_MAX` for the latter, validate `combine_len`, `mgrid`, `subtype`, and actual lengths, and perform appropriate permission checks. `__DIOTF` encodes direction and a size hint, not a validation proof; its structure size must remain below 16 KB. This integration slice does not implement that optional resource manager. [Out-of-band messages](https://qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.resmgr/topic/messages_HANDLING_io_msg.html) · [devctl messages](https://qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.resmgr/topic/messages_HANDLING_devctl.html) · [resource-manager validation](https://qnx.com/developers/docs/8.0/com.qnx.doc.security.system/topic/manual/write_resource_manager.html)

## Boundaries before extending to hardware

This is a local, cooperative, same-ABI integration test. The token declares dependencies; it does not authenticate the producer or prove its numerical calculation. Request IDs are bounded to 32 bits for this short trace experiment and replay rejection is per live connection. Reconnects and restarts require a coordinated deployment epoch, durable action identity, and ownership rules before use with actual effects. A single header is not a universal cross-machine clock-sync protocol.

Cancellation can race with an admission already in progress. A reply failure cannot undo an effect, so a real controller needs a queryable action state and idempotency/reconciliation semantics. The motor boundary must independently enforce execution TTL, state constraints, and a device-specific loss-of-command policy. No certification or physical-safety claim follows from this source.

The C motion runner makes the actual numeric scenario available as a first QNX process milestone. The next native IPC milestone is to split that computation into sensor/pose/fusion/gate processes, preserve their parent IDs in asynchronous evidence records, and collect a QNX process trace from the same run. Only that latter run supports the claim that the integrated native IPC demonstration, temporal check, numerical plant, and workbench are connected end to end on QNX 8.
