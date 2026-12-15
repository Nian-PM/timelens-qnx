# TimeLens Project Context & Engineering Guardrails (`AGENTS.md`)

Read `docs/timelens-omega-spec.md`, `README.md`, and `docs/claims-and-evidence.md` before changing any architecture contract, claim, or ABI.

---

## 1. Current Status (2026-12-15, Post-Audit v3 — Submission Ready)

- **TimeLens v1 (`tag: v1-baseline`, commit `777a78b`)**: Preserved intact — verified end-to-end on real QNX SDP 8.0 (`qcc 12.2.0`) and QNX Neutrino 8.0.0 (`procnto-smp-instr`, QEMU x86_64): 7-process live pipeline, 1,200,329 core assertions, 88,696 `.kev` trace lines (0 drops, 100% tick coverage), Tier-0 `_RESMGR_FLAG_BEFORE` interposer, 4,000-run host matrix, Chrome-verified 4-view Workbench (92/92 JS checks PASS), and v1 MCP tools.
- **TimeLens Ω (`docs/timelens-omega-spec.md`) — ALL M1 → M6 COMPLETE, AUDITED & DEMO-READY**: Implemented, formally verified (**Z3 5.5.0** 12 primitives / 9/9 20 ms `W_ext` reachability proofs / 85/432 transitions / non-diagonal Farkas witness + **Verus 0.2026.12.13** `48 verified, 0 errors`, 0 `admit`/0 `assume` abstract math lemmas + **`#![no_std]` Rust ↔ C11** `350,000` cases / `1,500,000` comparisons / `0` mismatches against `tl_omega.dll` `C9BAFBF7...7B4C845`), cold-audited by Codex (`gpt-6.3-astra`) with all P0/P1 issues fixed, and target-validated on **QNX 8.0.0 (`procnto-smp-instr`)** (79/79 native C11 assertions PASS, 8 live acts with live 160 ms monotonic vision-silence detection + Act 1 live control + Dual-Arm `30.0 mm` certified gap simultaneous `SIGKILL` `.kev` receipts `207,247` & `200,763` lines / `0` drops / `253` & `498` post-kill ticks, 14,400-run 9-way fair ablation with equal-auth `Funnel*` & `Pre-Branch Kill` `139 vs 0`, 200-seed Dual-Arm trials, 13/13 Chrome-verified `workbench_omega.html`, and 22/22 12-tool `timelens-mcp`). All Ω receipts live under `results/omega/` with zero v1 files overwritten.
- **Demo Video**: `D:\Desktop\compete\1\timelens-omega-demo-1080p.mp4` (`160.01 s`, `1920×1080 @ 24 fps`, mastered to `−14 LUFS`, see `docs/demo-script-en.md` and `docs/submission-copy.md`).

---

## 2. Non-Negotiable Engineering & Scientific Invariants

### A. Inherited v1 Provenance & Evidence Invariants (MUST remain intact)
- Observation support, represented state time, and publication time are distinct.
- Values and metadata name the same actual parent objects; cached payloads must never borrow fresh timestamps.
- `tl_join` is a pure bounded flat-semilattice join; checked transforms preserve prior failure flags and original observation age.
- Refused work is NEVER counted as successful task completion.
- Simulator ground truth is strictly for scoring/rendering and NEVER enters any controller, checker, or runtime decision.
- Never fabricate QNX results from Linux/Windows shims; host timing is not QNX timing; QEMU timing is not a formal hardware WCET proof.
- `rt_control_loop_ai: false` strictly enforced — AI/VLA may propose continuations offline/asynchronously, never inside the trusted hard-RT executor.

### B. New TimeLens Ω Architectural Invariants (MUST hold across M1–M6)
1. **Omission Closure at Every Reachable Node**: Removing ALL optional upstream dependencies (VLA, GPU, planner, vision, network) at ANY reachable node of an installed continuation MUST leave a locally executable certified path satisfying hard physical obligations $\Phi_{\text{hard}}$.
2. **Atomic Transactional `tl_install` with Final Entry Recheck**: Verify current physical state bounds both before validation and immediately before atomic swap. A rejected proposal MUST consume zero previously guaranteed physical options.
3. **Three-Valued Evidence Logic (`{TRUE, FALSE, UNKNOWN}`) + Payload Binding**: Missing, expired, mismatched-calib/session/clock (`tl_token` fails), wrong-generation, or untrusted-origin evidence evaluates strictly to `UNKNOWN` and can NEVER enable a conditional transition. Absence of obstacle evidence NEVER establishes obstacle-free clearance.
4. **Nested Physical Contracts (`NOMINAL` / `DEGRADED` / `UNASSURED`)**: Never claim a generic reflex after leaving a certified tube is safe. Model switching delay $\Delta_{\text{response}}$ explicitly ($G \to I_{\text{recovery}}$), and treat `UNASSURED` as a first-class honest runtime state.
5. **No Fake Complexity or Observability Claims**: Never write "O(1) µs" — state statically bounded operation counts and report measured distributions (`min/p50/p95/p99/max`). Preserve the truly unobservable disturbance negative control (`unmodeled_slip`) honestly.
6. **Fair Strong Baselines**: Always compare Ω against `timelens_v1`, `timelens_v1 + cmd_buffer`, `strong_simplex`, and `precomputed_funnel` under identical sensing, local compute, disturbances, and actuator authority.
7. **Monotonic Refinement for Multi-Device Commitments**: Replacement continuations MUST satisfy $\mathcal{O}_i^{\text{new}}(t) \subseteq \mathcal{O}_i^{\text{old}}(t)$ across active commitment intervals.
8. **Output Hygiene**: Keep verified v1 artifacts (`results/experiment-results.json`, `results/qnx-target/`) untouched; write all Ω experiments, QNX target runs, and `.kev` traces under `results/omega/`.

---

## 3. Authoritative Entry Points

### Preserved v1 Regression Checks
```sh
python3 host/build_workbench.py
node tests/test_workbench_logic.cjs
python3 tests/test_mcp.py
```

### TimeLens Ω Verified Entry Points (M1–M6 Complete, Post-Audit v3)
- Spec, Receipts, Copy & Honest Limits: `docs/timelens-omega-spec.md`, `docs/claims-and-evidence.md`, `docs/submission-copy.md`, `docs/demo-script-en.md`, `../handoff.md`
- Offline Z3 SMT Compiler & Certified Library: `compiler/certificate_generator.py`, `compiler/obligation_compiler.py` → generates `primitives/generated_contracts.h`, `primitives/compatibility_table.h`, `results/omega/z3_certificates.json` (`85/432` transitions, non-diagonal Farkas)
- Trusted C11 Kernel, Verus Proofs & Rust Differential: `include/tl_*.h`, `src/tl_*.c`, `tests/test_omega_core.c` (`79/79` PASS), `rust/tl_omega_core/verus/tl_omega_proofs.rs` (`48/48` PASS), `rust/tl_omega_core/tests/differential_c11.rs` (`350,000` cases / `0` mismatches)
- QNX 8.0 Native Suite & `.kev` Receipts: `qnx/tl_omega_*.c`, `qnx/run_omega_qnx_suite.sh`, `host/parse_omega_qnx.py` → `results/omega/qnx-target/omega-qnx-bundle.json`
- 9-Way Fair Ablation (14,400 Runs), Pluggable VLA Proposer & Dual-Arm: `experiments/omega_ablation.py`, `experiments/vla_proposer.py`, `experiments/dual_arm_commitments.py` → `results/omega/`
- Future-Branch-Tree Workbench & Upgraded 12-Tool MCP: `host/build_omega_workbench.py` → `host/workbench_omega.html` (`tests/verify_omega_workbench_browser.py` `13/13` PASS), `host/timelens_mcp.py` (`tests/test_mcp.py` `22/22` PASS)

Update `docs/claims-and-evidence.md` ONLY with real measured/proven artifacts, strictly separating proven model bounds from empirical QEMU/host measurements.
