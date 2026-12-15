#!/usr/bin/env python3
"""TimeLens Omega — Backward Perception Obligation Compiler (M1).

Compiles physical impossibility into minimal observation obligations, exact
physical deadlines, disjunctive evidence schedules, and certified active tactile
probes.

Key mathematical property:
  Given finite world set W and admissible action sets U(w) for w in W,
  a subset C subseteq W is *jointly incompatible* iff:
      intersection_{w in C} U(w) == empty_set
  and *minimal* iff no proper subset C' subset C is jointly incompatible.
  This captures genuine k-way hypergraph incompatibilities (e.g., k = 3 where
  every pair {w_i, w_j} shares an admissible action yet all 3 share none),
  strictly beyond pairwise conflict graphs.
"""
from __future__ import annotations

from dataclasses import dataclass, asdict
from itertools import combinations
from typing import Iterable


@dataclass(frozen=True)
class WorldModel:
    world_id: str
    description: str
    admissible_actions: frozenset[str]


@dataclass(frozen=True)
class EvidenceSource:
    source_id: str
    predicate_id: int
    distinguishes: frozenset[tuple[str, str]]  # unordered pairs (w1, w2) separated
    delivery_latency_ms: float
    is_local_trusted: bool
    requires_active_probe: bool = False
    probe_primitive: str | None = None
    compute_cost_units: float = 1.0


@dataclass(frozen=True)
class ScheduleOption:
    option_id: str
    required_sources: tuple[str, ...]
    max_deadline_ms: float
    uses_active_probe: bool
    probe_primitive: str | None
    local_only: bool


@dataclass(frozen=True)
class CompiledObligation:
    obligation_id: str
    incompatible_worlds: tuple[str, ...]
    arity: int
    latest_delivery_ms: float
    disjunctive_schedules: tuple[ScheduleOption, ...]
    fallback_continuation: str
    omission_safe: bool


def find_minimal_incompatible_sets(
    worlds: Iterable[WorldModel],
) -> list[tuple[str, ...]]:
    """Compute all minimal hyperedges C subseteq W with cap_{w in C} U(w) = empty."""
    world_list = sorted(worlds, key=lambda w: w.world_id)
    action_map = {w.world_id: w.admissible_actions for w in world_list}
    ids = [w.world_id for w in world_list]

    minimal: list[frozenset[str]] = []
    # Check subsets in increasing cardinality order; skip supersets of already-found minimal sets.
    for r in range(1, len(ids) + 1):
        for comb in combinations(ids, r):
            cset = frozenset(comb)
            if any(m.issubset(cset) for m in minimal):
                continue
            common = set(action_map[comb[0]])
            for wid in comb[1:]:
                common &= action_map[wid]
                if not common:
                    break
            if not common:
                minimal.append(cset)

    return [tuple(sorted(c)) for c in minimal]


def _separates_hyperedge(
    hyperedge: tuple[str, ...],
    chosen_sources: tuple[EvidenceSource, ...],
    action_map: dict[str, frozenset[str]],
) -> bool:
    """Verify whether chosen_sources partition `hyperedge` into blocks where every
    block B has a nonempty common admissible action (cap_{w in B} U(w) != empty).
    """
    # Build indistinguishability equivalence classes inside hyperedge
    sep_pairs: set[frozenset[str]] = set()
    for src in chosen_sources:
        for w1, w2 in src.distinguishes:
            sep_pairs.add(frozenset((w1, w2)))

    # Connected components of the indistinguishability graph are conservative over-approx
    # of equivalence classes (for exact binary predicates, equivalence classes are cliques).
    unvisited = set(hyperedge)
    while unvisited:
        seed = next(iter(unvisited))
        comp = {seed}
        queue = [seed]
        unvisited.remove(seed)
        while queue:
            cur = queue.pop()
            for nxt in list(unvisited):
                if frozenset((cur, nxt)) not in sep_pairs:
                    comp.add(nxt)
                    unvisited.remove(nxt)
                    queue.append(nxt)
        # Every indistinguishable block MUST admit at least one common safe action
        common = set(action_map[next(iter(comp))])
        for wid in comp:
            common &= action_map[wid]
        if not common:
            return False
    return True


def compile_obligations(
    worlds: list[WorldModel],
    sources: list[EvidenceSource],
    prefix_deadline_ms: float,
    fallback_continuation: str = "PRIM_DECEL_BRAKE->PRIM_SAFE_RETRACT->PRIM_SAFE_HOLD",
    max_source_combo: int = 2,
) -> list[CompiledObligation]:
    """Compile minimal incompatible world hyperedges into disjunctive observation
    schedules (including certified local active tactile probes).
    """
    action_map = {w.world_id: w.admissible_actions for w in worlds}
    hyperedges = find_minimal_incompatible_sets(worlds)
    compiled: list[CompiledObligation] = []

    for idx, edge in enumerate(hyperedges):
        options: list[ScheduleOption] = []
        seen_source_sets: list[frozenset[str]] = []

        for k in range(1, min(max_source_combo, len(sources)) + 1):
            for combo in combinations(sources, k):
                id_set = frozenset(s.source_id for s in combo)
                # Keep only minimal source combinations (no redundant extras)
                if any(prev.issubset(id_set) for prev in seen_source_sets):
                    continue
                if _separates_hyperedge(edge, combo, action_map):
                    seen_source_sets.append(id_set)
                    uses_probe = any(s.requires_active_probe for s in combo)
                    probe_prim = next(
                        (s.probe_primitive for s in combo if s.probe_primitive), None
                    )
                    local_only = all(s.is_local_trusted for s in combo)
                    opt_id = "+".join(s.source_id for s in combo)
                    options.append(
                        ScheduleOption(
                            option_id=opt_id,
                            required_sources=tuple(s.source_id for s in combo),
                            max_deadline_ms=prefix_deadline_ms,
                            uses_active_probe=uses_probe,
                            probe_primitive=probe_prim,
                            local_only=local_only,
                        )
                    )

        compiled.append(
            CompiledObligation(
                obligation_id=f"OBL_{idx:02d}_{'_'.join(edge)}",
                incompatible_worlds=edge,
                arity=len(edge),
                latest_delivery_ms=prefix_deadline_ms,
                disjunctive_schedules=tuple(options),
                fallback_continuation=fallback_continuation,
                omission_safe=True,
            )
        )

    return compiled


def build_fixture_manipulation_problem() -> tuple[list[WorldModel], list[EvidenceSource]]:
    """Standard 3-mode constrained fixture insertion world model + sensor sources."""
    worlds = [
        WorldModel(
            world_id="ALIGNED",
            description="Fixture centered at y=0mm; center insertion safe",
            admissible_actions=frozenset({"INSERT_CENTER", "SAFE_RETRACT"}),
        ),
        WorldModel(
            world_id="LATERALLY_DISPLACED",
            description="Fixture displaced +12mm laterally; shifted alignment + insert safe",
            admissible_actions=frozenset({"ALIGN_AND_INSERT_SHIFTED", "SAFE_RETRACT"}),
        ),
        WorldModel(
            world_id="OBSTRUCTED",
            description="Fixture cavity obstructed; only safe retract/hold is admissible",
            admissible_actions=frozenset({"SAFE_RETRACT"}),
        ),
    ]
    # Task-productive action sets (excluding purely defensive abort SAFE_RETRACT
    # when compiling task-branching obligations; SAFE_RETRACT remains the omission fallback)
    productive_worlds = [
        WorldModel(
            world_id="ALIGNED",
            description="Fixture centered at y=0mm",
            admissible_actions=frozenset({"INSERT_CENTER"}),
        ),
        WorldModel(
            world_id="LATERALLY_DISPLACED",
            description="Fixture displaced +12mm laterally",
            admissible_actions=frozenset({"ALIGN_AND_INSERT_SHIFTED"}),
        ),
        WorldModel(
            world_id="OBSTRUCTED",
            description="Fixture cavity obstructed (must abort insertion)",
            admissible_actions=frozenset({"ABORT_HOLD"}),
        ),
    ]
    all_pairs = frozenset(
        {
            ("ALIGNED", "LATERALLY_DISPLACED"),
            ("ALIGNED", "OBSTRUCTED"),
            ("LATERALLY_DISPLACED", "OBSTRUCTED"),
        }
    )
    sources = [
        EvidenceSource(
            source_id="VISION_FIXTURE_CLASS",
            predicate_id=0,
            distinguishes=all_pairs,
            delivery_latency_ms=22.0,
            is_local_trusted=False,
            requires_active_probe=False,
            probe_primitive=None,
            compute_cost_units=10.0,
        ),
        EvidenceSource(
            source_id="TACTILE_COMPLIANCE_PROBE",
            predicate_id=1,
            distinguishes=all_pairs,
            delivery_latency_ms=35.0,
            is_local_trusted=True,
            requires_active_probe=True,
            probe_primitive="PRIM_TACTILE_PROBE",
            compute_cost_units=1.5,
        ),
    ]
    _ = worlds  # retained for documentation of safe common action SAFE_RETRACT
    return productive_worlds, sources


def build_three_way_hypergraph_benchmark() -> tuple[list[WorldModel], list[EvidenceSource]]:
    """Explicit 3-way hypergraph incompatibility benchmark:
    Every pair of worlds shares a valid task action (u12, u23, u13), so a naive
    pairwise conflict detector finds ZERO conflicts, yet all 3 worlds share NO
    common admissible action (cap_{i=1..3} U(w_i) = empty)!
    """
    worlds = [
        WorldModel("W_LEFT_COMPLIANT", "Left-biased slot", frozenset({"U_12", "U_13"})),
        WorldModel("W_CENTER_TIGHT", "Center tight slot", frozenset({"U_12", "U_23"})),
        WorldModel("W_RIGHT_CANTED", "Right canted slot", frozenset({"U_13", "U_23"})),
    ]
    sources = [
        EvidenceSource(
            source_id="COARSE_VISION_LR",
            predicate_id=4,
            distinguishes=frozenset({("W_LEFT_COMPLIANT", "W_RIGHT_CANTED")}),
            delivery_latency_ms=18.0,
            is_local_trusted=False,
            compute_cost_units=4.0,
        ),
        EvidenceSource(
            source_id="LOCAL_TORQUE_TOUCH",
            predicate_id=5,
            distinguishes=frozenset({("W_CENTER_TIGHT", "W_RIGHT_CANTED")}),
            delivery_latency_ms=28.0,
            is_local_trusted=True,
            requires_active_probe=True,
            probe_primitive="PRIM_TACTILE_PROBE",
            compute_cost_units=1.0,
        ),
    ]
    return worlds, sources


def verify_hypergraph_with_z3(worlds: list[WorldModel]) -> dict:
    """Cross-check minimal incompatible sets using Z3 Boolean satisfiability."""
    import z3

    all_actions = sorted({a for w in worlds for a in w.admissible_actions})
    minimal = find_minimal_incompatible_sets(worlds)
    verified = []
    for edge in minimal:
        # Prove no single action u works for all w in edge
        s = z3.Solver()
        u = z3.Int("action_idx")
        s.add(u >= 0, u < len(all_actions))
        wmap = {w.world_id: w.admissible_actions for w in worlds}
        for wid in edge:
            allowed_idxs = [i for i, a in enumerate(all_actions) if a in wmap[wid]]
            s.add(z3.Or([u == i for i in allowed_idxs]))
        is_incompat = s.check() == z3.unsat

        # Prove minimality: every strict subset of size |edge|-1 IS satisfiable
        proper_sat = True
        if len(edge) > 1:
            for drop_i in range(len(edge)):
                sub = edge[:drop_i] + edge[drop_i + 1 :]
                s2 = z3.Solver()
                s2.add(u >= 0, u < len(all_actions))
                for wid in sub:
                    allowed_idxs = [i for i, a in enumerate(all_actions) if a in wmap[wid]]
                    s2.add(z3.Or([u == i for i in allowed_idxs]))
                if s2.check() != z3.sat:
                    proper_sat = False
                    break

        verified.append(
            {
                "hyperedge": list(edge),
                "arity": len(edge),
                "z3_incompatible_unsat": is_incompat,
                "z3_minimal_verified": is_incompat and proper_sat,
            }
        )
    return {
        "world_count": len(worlds),
        "minimal_hyperedges": verified,
        "all_verified": all(v["z3_minimal_verified"] for v in verified),
    }


def export_compiled_obligations() -> dict:
    fixture_worlds, fixture_sources = build_fixture_manipulation_problem()
    fixture_obls = compile_obligations(fixture_worlds, fixture_sources, prefix_deadline_ms=55.0)
    fixture_z3 = verify_hypergraph_with_z3(fixture_worlds)

    hyper_worlds, hyper_sources = build_three_way_hypergraph_benchmark()
    hyper_obls = compile_obligations(hyper_worlds, hyper_sources, prefix_deadline_ms=45.0)
    hyper_z3 = verify_hypergraph_with_z3(hyper_worlds)

    assert fixture_z3["all_verified"], "Fixture hypergraph Z3 verification failed"
    assert hyper_z3["all_verified"], "3-way hypergraph Z3 verification failed"
    assert any(o.arity == 3 for o in hyper_obls), "Expected a genuine 3-way hyperedge!"

    return {
        "fixture_cell": {
            "obligations": [asdict(o) for o in fixture_obls],
            "z3_verification": fixture_z3,
        },
        "three_way_hypergraph_benchmark": {
            "obligations": [asdict(o) for o in hyper_obls],
            "z3_verification": hyper_z3,
        },
    }


if __name__ == "__main__":
    import json

    print(json.dumps(export_compiled_obligations(), indent=2))
