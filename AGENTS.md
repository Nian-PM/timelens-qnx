# TimeLens project handoff

Read `README.md`, `docs/claims-and-evidence.md`, and the relevant section of
`docs/engineering-plan.zh-CN.md` before changing a claim or interface.

## Current status (2026-12-15)

Verified end-to-end on real QNX SDP 8.0 (`qcc 12.2.0`) and QNX Neutrino 8.0.0 (`procnto-smp-instr`, QEMU x86_64):
- 7 native QNX ELF binaries compiled cleanly (`timelens_native`, `motion_replay_qnx`, `tl_pose_rm`, `tl_actuator_rm`, `tl_interposer`, `tl_legacy_ctrl`, `tl_pipeline`), plus `test_core` (1,200,329 assertions PASS natively on QNX 8.0).
- 6-process live QNX 8.0 closed-loop pipeline verified (12 episodes, 0/744 vision misses, 884/884 wait-free SHM exports, `.kev` Priority Inheritance verified).
- Tier-0 `_RESMGR_FLAG_BEFORE` interposer verified on unmodified `tl_legacy_ctrl` (identical SHA-256, honestly stamped `TIER0_IO_ENVELOPE_ONLY`).
- `timelens-mcp` (6 tools, 13/13 tests pass, `rt_control_loop_ai: false`) and 4-view offline Workbench (92 JS checks + real Chrome PASS) verified.
Keep every honesty boundary below intact on future edits.

## What must remain true

- Observation support, represented state time, and publication time are distinct.
- Values and metadata name the same actual parent objects. A recently read
  object must not lend its provenance to an older cached payload.
- `tl_join` is a pure bounded summary join; creating span IDs or emit times is
  a separate event operation. Tests are evidence, not a formal code proof.
- Checked transforms preserve prior failure flags and original observation age.
- The current compact contract is one coordinated clock/config/session domain.
  Do not imply general distributed clock synchronization or malicious-producer
  detection without implementing and validating the missing mechanism.
- Refused work is not successful work. Preserve clean, unknown-provenance,
  gate-only, and unmodeled-slip comparisons in results.
- The simulator's truth is for scoring and rendering. It cannot enter the
  controller, provenance checker, or runtime policy decision.
- Log loss, semantic contract failure, and physical-model validity are separate
  facts. A SHA-256 identifies bytes; it is not an attestation or digital signature.
- A native QNX source file is not evidence that it compiled or ran. Never create
  fake QNX headers or a Linux shim and label its output a QNX result.
- Host timing is not QNX timing; batch averages are not single-call tail latency
  or WCET. Logical time is not a measured scheduler.
- The native smoke action is an admission counter. A physical actuator needs
  its own TTL, replay/idempotency, feedback, and loss-of-command contract.

## Entry points

```sh
make all test audit-proposal
make sanitize
ASAN_OPTIONS=detect_leaks=0 make -C qnx host-motion-check
python3 host/experiments.py --trials 10 --output results/quick
python3 host/build_workbench.py
node tests/test_workbench_logic.cjs
sh tools/qnx-preflight.sh
```

Full evaluation uses `--trials 200`. Do not overwrite the included full result
merely for a quick check. The C motion runner and native IPC have their own
targets in `qnx/Makefile`; use `qnx/README.md` for exact commands and limitations.
The portable C runner already matches Python outcomes, counters, reasons, and
selected numeric summaries for all 20 combinations at seed 10000. Preserve
`--describe-model` and the manifest/constant checks when modifying that runner.
This comparison is not target execution or a stepwise trace comparison.

The workbench script was tested with DOM/Canvas doubles. Real browser rendering
was blocked by unavailable Chromium in the original host; run
`tests/verify_workbench_browser.py` with an actual browser before claiming a
visual pass. Do not describe a generated chart as a browser screenshot.

## Native acceptance sequence

1. Activate the actual installed SDK; verify `qcc`, target headers, and target
   architecture. Record OS/SDK/toolchain versions and the source revision.
2. Compile and run the native client/server suite. Record success and failure
   JSON, expiry/cancellation behavior, and real `.kev` if available.
3. Compile the portable C logical-time motion runner for the target and compare
   its results to the same included exogenous-input tapes and host reference.
4. Connect the actual target sensing/fusion/actuation values to native IPC.
   Keep logical-time regressions separate from actual monotonic-time runs.
5. Correlate data-object/action IDs across the application log and kernel trace.
   Keep evidence loss and VM stalls visible.
6. Add a genuinely independent upstream integration only with a fixed commit,
   its license, adapter patch, and observed results. A self-written second demo
   does not establish independent adoption.

Update claim status only with corresponding real evidence. Keep public
submission and video text synchronized with the actual artifact. No repository,
video, or competition entry was published by the original preparation turn.
