# TimeLens Ω — The Physical Continuation Kernel (Architecture & Execution Specification)

> **Status**: **IMPLEMENTED, FORMALLY VERIFIED, QNX 8.0 TARGET-VALIDATED & DEMO-READY (Post-Audit v3, 2026-12-15)** — see [claims-and-evidence.md](claims-and-evidence.md) for all verified receipts and explicit honest boundaries  
> **Supersedes**: TimeLens v1 (`tag: v1-baseline`, commit `777a78b` — preserved intact as substrate & ablation baseline)  
> **Origin**: Cross-model co-invention + three zero-history adversarial cold audits between Antigravity (Gemini) and Codex (`gpt-6.3-astra`), with all P0/P1 findings remediated and re-verified on live QNX 8.0  
> **Demo Video**: `D:\Desktop\compete\1\timelens-omega-demo-1080p.mp4` (`160.01 s`, `1920×1080 @ 24 fps`, `−14 LUFS`, see [demo-script-en.md](demo-script-en.md)).

---

## 1. Central Thesis & Generational Identity

> **When software stops executing, physics continues.**  
> **A physical computer should accept a command only when it can also accept responsibility for what happens next.**  
> **Install executable futures. Preserve them through failure.**

| Dimension | Specification |
|---|---|
| **One Central Object** | **Proof-Carrying Physical Continuation** (bounded conditional feedback policy graph + offline-proven primitive contracts + machine-checkable composition certificate) |
| **One Core Invariant** | **Omission Closure** — every installed continuation preserves all hard physical obligations $\Phi_{\text{hard}}$ even if EVERY optional upstream dependency (VLA, GPU, planner, vision, network) disappears simultaneously at ANY reachable node |
| **Three External Operations** | `tl_install()` · `tl_observe()` · `tl_inspect()` (exposed on QNX 8.0 via Resource Manager `devctl()` without kernel patches) |
| **Scheduling Breakthrough** | **When Motion Moves Deadlines** — physical prefixes induce **set-valued disjunctive evidence-delivery schedules** $\mathcal{D}_p$ (e.g., `Vision ≤ 75 ms OR Tactile ≤ 40 ms`); joint physical–computational admission selects motion + schedule together |
| **Perception Breakthrough** | **Backward Compilation from Physical Impossibility** — hypergraph of jointly incompatible worlds ($\bigcap_{w\in C} U(w) = \varnothing$) derives minimal observation obligations, exact physical deadlines, and certified active physical probes |
| **Flagship Demonstration** | **Five-Act《Kill the Brain》** on real QNX 8.0 + Future-Branch-Tree Workbench |
| **Primary 100× Research Target** | Guaranteed productive autonomy under upstream outage $H_{\text{prod}}$ (target: ~10 ms command-stream baseline → ~1,000 ms certified continuation, measured fairly against strong command-buffer, Simplex, and funnel baselines) |

---

## 2. Paradigm Comparison & Scientific Honesty Boundaries

| Existing Work | Primary Abstraction | What Ω Adds (Honest Delta) |
|---|---|---|
| **TimeLens v1** (`v1-baseline`) | 64B provenance semilattice `tl_token` | Upgrades from passive provenance gate to **omission-closed executable future**; retains `tl_token` as branch-evidence guard |
| **ROS 2 `tf2`** | Historical coordinate transforms | Verifies future physical commitments across alternative observations & omission failures |
| **CARET / TILDE / Message Flow Analysis** | Causal message chains & data age | Enforces conditional physical execution and local fallback rather than offline/passive diagnosis |
| **`µRT`** | Runtime latency/synchronicity/rate contracts | Derives disjunctive computation obligations from physical motion; survives silent producer death structurally via omission closure |
| **NASA Ogma / R2U2 (Rust+Verus)** | Verified temporal runtime monitors | Carries independently executable certified physical responses & atomic replacement, not verdict-only alarms |
| **NASA Simplex / `dL_RTA`** | Safe switching to trusted backup | Installs bounded multi-branch conditional continuations with explicit omission closure, evidence provenance, and horizon-extending prefixes |
| **Chronoscope** | Task RTA vs QNX `.kev` trace | Jointly admits **physical prefixes + disjunctive computational schedules** (motion moves deadlines) |
| **Async VLA Action Chunking** | Smooth overlapping action chunks | Verifies conditional commitments & failure-independent execution without trusting neural uncertainty for hard safety |
| **Certified Control / Funnel Libraries** | Precomputed robust motion funnels | Composes funnels with provenance-gated evidence predicates, disjunctive timing obligations, omission closure, and atomic transactional replacement |

**Strict Honesty Rules (Non-Negotiable)**:
- Never claim "O(1) µs" — state statically bounded operation counts ($T_{\text{install}} \le N_{\max} c_n + E_{\max} c_e + P_{\max} c_p + c_0$) and report measured target distributions (`min/p50/p95/p99/max`).
- Never claim software can detect truly unobservable physical disturbances (`unmodeled_slip` negative control MUST remain intact and honest).
- Separate **proven guarantees** (under declared model/hardware contracts) from **empirical measurements** (QEMU/simulation/learned proposals).
- Keep `rt_control_loop_ai: false` — untrusted AI/VLA may propose continuations, distinctions, and probes, but NEVER directly commands the actuator or enters the trusted checker.

---

## 3. Formal Core & Data Model

### 3.1 Omission Closure (Core Invariant)
Let $C$ be an installed continuation, $D_{\text{local}}$ its mandatory trusted local dependencies, $D_{\text{optional}}$ optional upstream dependencies, $\Sigma_{\text{omit}}$ all permitted message omission/delay/loss patterns at any reachable execution point, $\mathcal{W}$ modeled physical disturbances, and $\Phi_{\text{hard}}$ hard physical obligations:
$$\forall \sigma \in \Sigma_{\text{omit}},\;\forall w \in \mathcal{W}:\quad \operatorname{Exec}(C, \sigma, w) \models \Phi_{\text{hard}}$$
Task completion $\Phi_{\text{task}}$ may additionally depend on specified evidence delivery; losing $\Phi_{\text{task}}$ must NEVER compromise $\Phi_{\text{hard}}$.

### 3.2 Two-Timescale Proof-Carrying Verification ("Prove Physics Once, Check Composition Repeatedly")
- **Offline Certified Primitive Library** (`primitives/`): finite versioned library of verified feedback primitives:
  $$P_j = (I_j,\; \pi_j,\; F_j(t),\; O_j,\; A_j,\; R_j)$$
  (entry set, trusted local feedback law, continuous-time reachable funnel/tube, outcome-indexed terminal sets, sensing/world assumptions, local WCET/resource budget).
- **Compact Geometric Interfaces**:
  - Phase 1–2 primary format: **fixed-direction polytopes** $X(h) = \{x : Hx \le h\}$ (fixed matrix $H$, integer/fixed-point conservative rounding; containment reduces to $h_A \le h_B \Rightarrow X(h_A) \subseteq X(h_B)$) + finite hidden modes + pre-verified compatibility table generated offline (with Z3/exact arithmetic verification).
  - Phase 2+ extension: **explicit Farkas algebraic containment witnesses** ($\Lambda A = C,\; \Lambda b \le d,\; \Lambda \ge 0 \Rightarrow P \subseteq Q$) checked in bounded arithmetic.
- **Concrete C11 Core Headers** (`include/tl_continuation.h`, `include/tl_certificate.h`, `include/tl_obligation.h`):
  - Fixed capacities (`TL_MAX_NODES = 16`, `TL_MAX_EDGES = 48`, `TL_MAX_PREDICATES = 16`, `TL_MAX_OUT_EDGES = 4`), zero dynamic allocation, DAGs terminating in certified invariant resting/holding modes.
  - `tl_node`: `primitive`, `parameters` (contract ID), `duration_ticks`, `first_edge`, `edge_count`, `timeout_next`, `rupture_next`, `is_invariant_terminal`.
  - `tl_edge`: `predicate`, `evidence_contract`, `earliest_tick`, `latest_tick`, `target`, `precedence`, `required_truth` (`TRUE` or `FALSE`, never `UNKNOWN`).
  - `tl_certificate`: `library_version`, `model_version`, `entry_contract`, `terminal_contract`, `transition_proof[TL_MAX_EDGES]`, `timeout_proof[TL_MAX_NODES]`, `rupture_proof[TL_MAX_NODES]`, optional `occupancy_commitment_id`.
  - `tl_evidence`: binds `generation`, `sequence`, `predicate`, `provenance_contract`, `payload_digest/ref`, `tl_token provenance` (64B v1 token!), `trusted_origin`, `truth_value`, `integrity_tag` (prevents payload substitution & stale laundering).

### 3.3 Atomic Transactional `tl_install` Obligations (10 Mandatory Checks)
1. **Structural validity** (bounds, DAG acyclicity, no overflow, valid edge ranges).
2. **Primitive & parameter validity** (every node references an approved versioned primitive contract).
3. **Entry validity (checked TWICE — pre-check + final atomic recheck right before swap)** against current conservative physical state bounds.
4. **Continuous safety** (every primitive tube $F_j(t) \subseteq S_{\text{safe}}$).
5. **Transition closure** (every conditional edge's exit-at-window $\subseteq$ successor entry contract via verified proof ID).
6. **Omission closure at EVERY reachable node** (every non-terminal node has a certified `timeout_next` whose path with all optional edges erased reaches a certified invariant terminal node).
7. **Nested rupture closure** (declared recoverable deviation class $G \to I_{\text{recovery}}$ with switching delay $\Delta_{\text{response}}$ has a certified `rupture_next`).
8. **Resource closure** (local tick WCET, sensor rates, and timing sources fit reserved local budget).
9. **Commitment refinement** (if multi-device occupancy commitment is active, $\mathcal{O}^{\text{new}}(t) \subseteq \mathcal{O}^{\text{old}}(t)$ over the committed horizon).
10. **Atomic activation & zero-loss rejection**: if ANY check fails, reject with structured reason mask and leave active continuation $C_0$ untouched (**a rejected proposal consumes zero previously guaranteed physical options**).

### 3.4 Three-Valued Evidence & Nested Physical Contracts
- **Evidence Logic**: Every predicate evaluates in $\{\text{TRUE}, \text{FALSE}, \text{UNKNOWN}\}$. Missing, expired, mismatched-calib/clock/session (`tl_token` fails), wrong-generation, or untrusted-origin evidence evaluates strictly to **`UNKNOWN`**. Negative clearance ("no obstacle") requires valid positive evidence of `FALSE`, never absence of `TRUE`.
- **Nested Physical Assurance Regions**:
  - $N \subset G \subset R$:
    - **`NOMINAL`**: inside nominal certified tube $N$.
    - **`DEGRADED`**: exited $N$ into guarded zone $G$, where $\operatorname{Reach}(G, [0, \Delta_{\text{response}}], \mathcal{W}_{\text{ext}}) \subseteq I_{\text{recovery}}$ triggers certified `rupture_next`.
    - **`UNASSURED`**: first-class honest state when evidence cannot establish remaining guarantee (executes best-effort emergency reflex & stamps loss of assurance explicitly in logs/Workbench).

### 3.5 Elastic Commit Horizons & Backward-Compiled Perception
- **Prefix-to-Schedule Map**: Each certified physical prefix $p \in \mathcal{P}(z)$ maps to $(\mathcal{D}_p, J_p, C_p, F_p)$, where $\mathcal{D}_p$ is a **set of admissible disjunctive evidence-delivery schedules** (e.g., $c_{\text{vision}} \le 75\text{ ms} \lor c_{\text{tactile}} \le 40\text{ ms}$) and job response time $R_j(p, s)$ can depend on $p$ itself.
- **Joint Admission**:
  $$p^\star = \arg\min_{p \in \mathcal{P}(z)} C_p \quad \text{s.t.} \quad \exists s \in \mathcal{S}(r):\;\operatorname{Outcomes}(s) \subseteq \mathcal{D}_p$$
  If no task-preserving pair is admissible, stay on the omission-closed local strategy.
- **Backward Perception Compiler** (`compiler/obligation_compiler.py`):
  - Given world set $W$ and admissible action sets $U(w)$, detect minimal jointly incompatible hyperedges $C \subseteq W$ with $\bigcap_{w \in C} U(w) = \varnothing$ (including 3-way incompatibilities where every pair shares an action!).
  - Emit structured `Obligation` objects (required distinction, latest delivery time, disjunctive acceptable evidence predicates OR certified tactile probe primitive, fallback continuation).

### 3.6 Three External Operations (QNX 8.0 `devctl` ABI)
1. `tl_install(handle, proposal, certificate, expected_gen, &installed_gen)`
2. `tl_observe(handle, bound_evidence)`
3. `tl_inspect(handle, &status)` → returns `generation`, `snapshot_time_ns`, `next_commit_ns`, `local_autonomy_ns`, `unresolved_predicates`, `obligation_set_id`, `active_node`, `assurance_mode` (`NOMINAL`/`DEGRADED`/`UNASSURED`), `fault_flags`.

### 3.7 Multi-Arm / Multi-Robot Physical Commitments (Gen-2 Layer)
- Each independently executing continuation exports conservative occupancy $\mathcal{O}_i(t)$ covering ALL permitted branches, ALL omission paths, ALL recovery paths, clock uncertainty, and terminal resting occupancy.
- Sufficient mutual exclusion: $\forall t \ge t_0,\; \mathcal{O}_A(t) \cap \mathcal{O}_B(t) = \varnothing$.
- Replacement rule: $\mathcal{O}_i^{\text{new}}(t) \subseteq \mathcal{O}_i^{\text{old}}(t)$ across outstanding commitment intervals — guarantees collision-freedom even if BOTH planners and wireless comms die simultaneously.

---

## 4. Flagship Scenario & Experimental Matrix

### 4.1 Hybrid Manipulation Cell — Five-Act《Kill the Brain》
- **Single-arm (M1–M4) → Dual-arm shared-workspace extension (M5)**:
  - Constrained fixture insertion while supporting a load; 3 hidden fixture contact modes (`ALIGNED`, `LATERALLY_DISPLACED`, `OBSTRUCTED`) sharing a common certified approach prefix, plus a certified low-force tactile probe primitive and invariant safe-hold / safe-retract terminals.
  - **Act 1**: All timestamps & deadlines green (`v1`/`Chronoscope` green), yet hidden contact mode unresolved → Workbench shows shrinking commit horizon & exact missing distinction.
  - **Act 2 (Move the Deadline)**: Inject 48 ms compute delay (> 18 ms fast-approach deadline) → joint admission switches to extended prefix (`18 ms → 55 ms` deadline, `+7 ms` slack, task admitted).
  - **Act 3 (Act to Decide)**: Withdraw vision guarantee completely → system selects certified tactile probe node, resolves contact mode locally with zero vision inference.
  - **Act 4 (Kill the Brain)**: `SIGKILL` upstream planner, vision node, and asynchronous VLA proposer simultaneously on QNX 8.0 → `tl_actuator_rm` continuation executor completes the certified local maneuver and settles into the invariant terminal configuration with 0 safety violations.
  - **Act 5 (Betray the Model)**: (a) Observable fixture disturbance inside guarded region $G$ → certified `DEGRADED` recovery; (b) Truly unobservable displacement → honest `UNASSURED` / negative-control boundary demonstration (with external ground-truth instrumentation showing why no software can fabricate observability).

### 4.2 Mandatory 8-Way Ablation Matrix (Fair Comparison!)
All 8 methods run under identical physical plant, sensor noise, disturbances, outage start times, and local actuator authority:
1. `timelens_v1` (baseline provenance gate)
2. `timelens_v1_cmd_buffer` (v1 + optimized open-loop command buffer — eliminates trivial buffer advantage)
3. `strong_simplex` (state-of-the-art Simplex recoverability switch to fixed backup)
4. `precomputed_funnel` (feedback funnel library without omission-closed conditional branching/provenance)
5. `omega_fixed_prefix` (Ω without elastic prefix selection)
6. `omega_elastic_prefix` (Ω + elastic motion-coupled deadlines)
7. `omega_alt_obligations` (Ω + disjunctive observation obligations + tactile probe)
8. `omega_full` (Full omission-closed transactional installation + nested contracts + provenance-gated 3-valued evidence)

**Key Reported Metrics**: Guaranteed productive autonomy $H_{\text{prod}}$ (ms & ratio $G_{\text{autonomy}}$), max tolerated inference delay, task completion under faults, unnecessary fallback rate, AI calls & observation bytes per task, `install()` & tick `ClockCycles()` latency (`min/p50/p95/p99/max`), trusted RAM footprint, invalid-evidence acceptance (`0`), unsafe-certificate acceptance (`0`), negative-control honesty.

---

## 5. Phased Implementation Plan (For Next Session — M1 to M6)

Target repository layout inside `D:\Desktop\compete\1\timelens-qnx\` (preserving v1 untouched):
- `include/tl_continuation.h`, `include/tl_certificate.h`, `include/tl_obligation.h`
- `src/tl_verify.c`, `src/tl_execute.c`, `src/tl_evidence.c`, `src/tl_admission.c`
- `primitives/primitive_library.c`, `primitives/generated_contracts.h`, `primitives/compatibility_table.h`
- `compiler/obligation_compiler.py`, `compiler/certificate_generator.py`, `compiler/continuation_builder.py`, `compiler/joint_admission.py`
- `rust/tl_omega_core/` (`#![no_std]` independent Rust reference checker + exhaustive property tests matching C11 checker bit-for-bit)
- `qnx/tl_omega_actuator_rm.c`, `qnx/tl_omega_brain.c`, `qnx/tl_omega_tactile.c`, `qnx/tl_omega_vision.c`, `qnx/run_omega_qnx_suite.sh`
- `experiments/omega_fixture_game.py`, `experiments/omega_ablation.py`, `experiments/dual_arm_commitments.py`
- `host/workbench_omega.html` (or upgraded multi-view `host/workbench.html` featuring the live **Future-Branch-Tree**, commit-horizon scrubber, 5-act replay, `.kev` correlation, and 8-way ablation charts) + upgraded `host/timelens_mcp.py` tools.

**Milestones**:
- **M1 — Offline Compiler & Certified Primitive Library**: Build `compiler/` (hypergraph incompatibility finder, Z3/exact polytope compatibility generator, disjunctive schedule & joint admission solver, 3-mode fixture physics + nested $N \subset G \subset R$ contracts).
- **M2 — Trusted C11 Continuation Kernel + `#![no_std]` Rust Reference Checker**: Implement `tl_verify.c` (all 10 transactional obligations + omission closure DFS/DP), `tl_execute.c` (deterministic tick + nested rupture + invariant terminal), `tl_evidence.c` (v1 `tl_token` + payload binding + 3-valued logic), `tl_admission.c`, plus exhaustive unit/adversarial/fuzz tests AND `#![no_std]` Rust differential equivalence tests.
- **M3 — Real QNX 8.0 Multi-Process 《Kill the Brain》 Execution & `.kev` Receipts**: Compile with QNX SDP 8.0 `qcc 12.2.0`, run all 5 Acts live on QNX 8.0.0 QEMU (`procnto-smp-instr`), execute real `SIGKILL` of upstream brain/VLA/vision processes mid-maneuver, capture real `ClockCycles()` and `.kev` traces with zero drops.
- **M4 — 8-Way Monte Carlo Ablation Matrix & Pluggable Async VLA Proposer**: Run fair large-scale ablation (200+ seeds × fault/outage sweeps), quantify $H_{\text{prod}}$, deadline elasticity, probe savings, and negative-control honesty; wire pluggable async VLA/policy proposer interface.
- **M5 — Dual-Arm Physical Commitments (`O_A ∩ O_B = ∅`)**: Demonstrate two independent QNX continuation executors with monotonic occupancy refinement surviving simultaneous planner kill + comms blackout with zero collision.
- **M6 — Future-Branch-Tree Workbench, Upgraded MCP Server & Cold Codex Review**: Build Chrome-verified interactive Future-Branch-Tree Workbench + upgraded MCP tools + run fresh zero-history Codex cold review & fix all findings. **STOP before video creation and report to user for discussion.**
