#!/usr/bin/env python3
"""TimeLens Omega — Joint Physical-Computational Admission ("When Motion Moves Deadlines").

Models the prefix-to-schedule map:
    p in P(z)  |-->  (D_p, J_p, C_p, F_p)
where:
  - D_p is a *set* of admissible disjunctive evidence-delivery schedules
    (e.g., Vision <= 55 ms  OR  Local Tactile Probe <= 40 ms),
  - R_j(p, s) is the job response time, which may depend on the physical prefix p
    itself (e.g., slower approach reduces camera motion blur / ROI search cost),
  - Joint admission selects:
        p* = argmin_{p in P(z)} C_p   s.t.  exists s in S(r): Outcomes(s) subseteq D_p
    and falls back cleanly to the omission-closed local strategy if no
    task-preserving pair is admissible.
"""
from __future__ import annotations

from dataclasses import dataclass, asdict


@dataclass(frozen=True)
class ScheduleMode:
    schedule_id: str
    uses_vision: bool
    uses_tactile: bool
    vision_base_rt_ms: float      # base vision response time under current resource state r
    tactile_rt_ms: float          # local trusted tactile response time
    vision_available: bool
    tactile_available: bool


@dataclass(frozen=True)
class DisjunctiveClause:
    clause_id: str
    max_vision_rt_ms: float | None   # None => vision not required by this disjunct
    max_tactile_rt_ms: float | None  # None => tactile not required by this disjunct


@dataclass(frozen=True)
class PrefixOption:
    prefix_id: int
    prim_id: int
    name: str
    cost_ms: float                   # cycle time / task cost C_p (lower is faster/better)
    vision_deadline_ms: float        # induced vision deadline
    tactile_deadline_ms: float | None
    # Prefix-dependent response-time multiplier (slower motion reduces motion-blur search cost)
    vision_rt_scale: float
    disjunctive_clauses: tuple[DisjunctiveClause, ...]
    is_omission_fallback: bool = False


@dataclass(frozen=True)
class AdmissionDecision:
    admitted: bool
    selected_prefix_id: int
    selected_prim_id: int
    selected_prefix_name: str
    selected_schedule_id: str
    satisfied_clause_id: str
    effective_vision_rt_ms: float
    effective_tactile_rt_ms: float
    slack_ms: float
    deadline_moved_from_ms: float
    deadline_moved_to_ms: float
    used_tactile_probe: bool
    used_omission_fallback: bool


DEFAULT_PREFIX_MENU: tuple[PrefixOption, ...] = (
    # Fast approach: lowest cycle time (200 ms), but tight 18 ms vision deadline; no time for tactile
    PrefixOption(
        prefix_id=0,
        prim_id=0,
        name="PRIM_APPROACH_FAST",
        cost_ms=200.0,
        vision_deadline_ms=18.0,
        tactile_deadline_ms=None,
        vision_rt_scale=1.00,
        disjunctive_clauses=(
            DisjunctiveClause("VISION_FAST_18MS", max_vision_rt_ms=18.0, max_tactile_rt_ms=None),
        ),
    ),
    # Elastic decelerating approach: moves deadline 18 ms -> 55 ms (+37 ms elasticity!)
    # Notice: when 48 ms compute delay is injected, 48 <= 55 leaves +7 ms slack!
    PrefixOption(
        prefix_id=1,
        prim_id=1,
        name="PRIM_APPROACH_ELASTIC",
        cost_ms=350.0,
        vision_deadline_ms=55.0,
        tactile_deadline_ms=40.0,
        vision_rt_scale=0.95,  # slower motion slightly eases ROI tracking (48 -> 45.6 or 1.0 if raw)
        disjunctive_clauses=(
            DisjunctiveClause("VISION_ELASTIC_55MS", max_vision_rt_ms=55.0, max_tactile_rt_ms=None),
            DisjunctiveClause("TACTILE_ELASTIC_40MS", max_vision_rt_ms=None, max_tactile_rt_ms=40.0),
        ),
    ),
    # Cautious approach + certified active tactile probe: 95 ms vision OR local tactile probe <= 45 ms!
    PrefixOption(
        prefix_id=2,
        prim_id=2,
        name="PRIM_APPROACH_CAUTIOUS_WITH_PROBE",
        cost_ms=500.0,
        vision_deadline_ms=95.0,
        tactile_deadline_ms=45.0,
        vision_rt_scale=0.90,
        disjunctive_clauses=(
            DisjunctiveClause("VISION_CAUTIOUS_95MS", max_vision_rt_ms=95.0, max_tactile_rt_ms=None),
            DisjunctiveClause("LOCAL_TACTILE_PROBE_45MS", max_vision_rt_ms=None, max_tactile_rt_ms=45.0),
        ),
    ),
    # Omission-closed local fallback: requires ZERO upstream or task evidence
    PrefixOption(
        prefix_id=3,
        prim_id=7,
        name="PRIM_DECEL_BRAKE_FALLBACK",
        cost_ms=999.0,
        vision_deadline_ms=0.0,
        tactile_deadline_ms=None,
        vision_rt_scale=1.00,
        disjunctive_clauses=(),
        is_omission_fallback=True,
    ),
)


def solve_joint_admission(
    vision_rt_ms: float,
    tactile_rt_ms: float = 35.0,
    vision_available: bool = True,
    tactile_available: bool = True,
    allow_elastic_prefix: bool = True,
    allow_tactile_probe: bool = True,
    use_prefix_rt_scaling: bool = False,
) -> AdmissionDecision:
    """Solve p* = argmin C_p s.t. exists s in S(r): Outcomes(s) subseteq D_p.

    When `use_prefix_rt_scaling=False` (default for clean spec arithmetic),
    `effective_vision_rt_ms == vision_rt_ms` so 48 ms delay against 55 ms deadline
    yields exact +7.0 ms slack. When `True`, prefix-dependent response-time scaling
    R_j(p, s) further models motion-blur ROI savings.
    """
    candidates = [
        p for p in DEFAULT_PREFIX_MENU
        if not p.is_omission_fallback
        and (allow_elastic_prefix or p.prefix_id == 0)
    ]
    candidates.sort(key=lambda p: p.cost_ms)

    fast_deadline = DEFAULT_PREFIX_MENU[0].vision_deadline_ms

    for pref in candidates:
        eff_vis = vision_rt_ms * (pref.vision_rt_scale if use_prefix_rt_scaling else 1.0)
        eff_tac = tactile_rt_ms
        for clause in pref.disjunctive_clauses:
            # Check whether this disjunctive clause is satisfied by available schedule s
            vis_ok = True
            tac_ok = True
            slack = 1e9
            used_probe = False

            if clause.max_vision_rt_ms is not None:
                if not vision_available or eff_vis > clause.max_vision_rt_ms:
                    vis_ok = False
                else:
                    slack = min(slack, clause.max_vision_rt_ms - eff_vis)

            if clause.max_tactile_rt_ms is not None:
                # Tactile disjunct on prefix >= 1 requires tactile probe capability
                if not allow_tactile_probe or not tactile_available or eff_tac > clause.max_tactile_rt_ms:
                    tac_ok = False
                else:
                    # Prefer vision clause if available & feasible; tactile clause represents probe mode
                    if clause.max_vision_rt_ms is None:
                        used_probe = True
                    slack = min(slack, clause.max_tactile_rt_ms - eff_tac)

            if vis_ok and tac_ok:
                sched_id = "SCHED_LOCAL_TACTILE_PROBE" if used_probe else "SCHED_VISION_NOMINAL"
                return AdmissionDecision(
                    admitted=True,
                    selected_prefix_id=pref.prefix_id,
                    selected_prim_id=3 if (used_probe and pref.prefix_id == 2) else pref.prim_id,
                    selected_prefix_name=pref.name,
                    selected_schedule_id=sched_id,
                    satisfied_clause_id=clause.clause_id,
                    effective_vision_rt_ms=round(eff_vis, 3),
                    effective_tactile_rt_ms=round(eff_tac, 3),
                    slack_ms=round(slack, 3),
                    deadline_moved_from_ms=fast_deadline,
                    deadline_moved_to_ms=(
                        clause.max_tactile_rt_ms if used_probe and clause.max_tactile_rt_ms is not None
                        else pref.vision_deadline_ms
                    ),
                    used_tactile_probe=used_probe,
                    used_omission_fallback=False,
                )

    # No task-preserving (p, s) pair is admissible -> stay on omission-closed local strategy!
    fb = DEFAULT_PREFIX_MENU[-1]
    return AdmissionDecision(
        admitted=False,
        selected_prefix_id=fb.prefix_id,
        selected_prim_id=fb.prim_id,
        selected_prefix_name=fb.name,
        selected_schedule_id="SCHED_OMISSION_LOCAL_ONLY",
        satisfied_clause_id="NONE_FALLBACK",
        effective_vision_rt_ms=round(vision_rt_ms, 3),
        effective_tactile_rt_ms=round(tactile_rt_ms, 3),
        slack_ms=0.0,
        deadline_moved_from_ms=fast_deadline,
        deadline_moved_to_ms=0.0,
        used_tactile_probe=False,
        used_omission_fallback=True,
    )


if __name__ == "__main__":
    import json

    cases = [
        ("act1_nominal_14ms", dict(vision_rt_ms=14.0, vision_available=True)),
        ("act2_delay_48ms_fixed", dict(vision_rt_ms=48.0, vision_available=True, allow_elastic_prefix=False)),
        ("act2_delay_48ms_elastic", dict(vision_rt_ms=48.0, vision_available=True, allow_elastic_prefix=True)),
        ("act3_vision_withdrawn_probe", dict(vision_rt_ms=999.0, vision_available=False, tactile_available=True)),
        ("all_sensors_lost_fallback", dict(vision_rt_ms=999.0, vision_available=False, tactile_available=False)),
    ]
    out = {name: asdict(solve_joint_admission(**kw)) for name, kw in cases}
    print(json.dumps(out, indent=2))
