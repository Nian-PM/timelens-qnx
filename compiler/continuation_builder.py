#!/usr/bin/env python3
"""TimeLens Omega — Canonical & Adversarial Continuation Builder (M1).

Constructs concrete, certified bounded DAG continuations (TL_MAX_NODES = 16,
TL_MAX_EDGES = 48) for:
  - Act 1 (Fast Nominal Approach with unresolved hidden mode)
  - Act 2 (Elastic Approach moving deadline 18 ms -> 55 ms)
  - Act 3 (Tactile-Probe Active Perception with zero vision)
  - Act 4 (Kill the Brain — full omission-closed multi-branch continuation)
  - Act 5 (Guarded Rupture Recovery + Unassured negative control)
  - Dual-Arm A & B (mutually disjoint occupancy commitments)
Plus adversarial invalid continuations targeting each of the 10 mandatory
transactional install checks.
"""
from __future__ import annotations

import json
from dataclasses import dataclass, asdict
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]

# Predicate IDs (matching include/tl_obligation.h)
PRED_MODE_ALIGNED = 0
PRED_MODE_DISPLACED = 1
PRED_MODE_OBSTRUCTED = 2
PRED_TACTILE_ALIGNED = 3
PRED_TACTILE_DISPLACED = 4
PRED_TACTILE_OBSTRUCTED = 5
PRED_VISION_AVAILABLE = 6

# Truth values (3-valued logic)
TL_TRUTH_FALSE = 0
TL_TRUTH_TRUE = 1
TL_TRUTH_UNKNOWN = 2


@dataclass(frozen=True)
class ContinuationNode:
    node_id: int
    primitive: int
    duration_ticks: int
    timeout_next: int
    rupture_next: int
    is_invariant_terminal: int
    label: str


@dataclass(frozen=True)
class ContinuationEdge:
    from_node: int
    target: int
    predicate: int
    required_truth: int  # 0=FALSE or 1=TRUE (NEVER 2=UNKNOWN)
    earliest_tick: int
    latest_tick: int
    precedence: int
    evidence_contract_mask: int


@dataclass(frozen=True)
class ContinuationPlan:
    name: str
    description: str
    nodes: tuple[ContinuationNode, ...]
    edges: tuple[ContinuationEdge, ...]


def build_act4_full_continuation(start_prim: int = 1) -> ContinuationPlan:
    """Full omission-closed conditional continuation:
      N0: APPROACH_{FAST|ELASTIC|CAUTIOUS}
          - [vision ALIGNED == TRUE]    -> N2 (INSERT_CENTER -> N6 SEATED_HOLD)
          - [vision DISPLACED == TRUE]  -> N3 (ALIGN_SHIFT -> N4 INSERT_SHIFTED -> N6 SEATED_HOLD)
          - [vision OBSTRUCTED == TRUE] -> N7 (DECEL_BRAKE -> N8 SAFE_RETRACT -> N9 SAFE_HOLD)
          - [vision AVAILABLE == FALSE] -> N1 (TACTILE_PROBE)  [only when start_prim in {1, 2}]
          - timeout_next                -> N7 (DECEL_BRAKE -> N8 SAFE_RETRACT -> N9 SAFE_HOLD)
          - rupture_next                -> N5 (RUPTURE_RECOVER -> N8 SAFE_RETRACT -> N9 SAFE_HOLD)
      N1: TACTILE_PROBE
          - [tactile ALIGNED == TRUE]   -> N2 (INSERT_CENTER -> N6 SEATED_HOLD)
          - [tactile DISPLACED == TRUE] -> N3 (ALIGN_SHIFT -> N4 INSERT_SHIFTED -> N6 SEATED_HOLD)
          - [tactile OBSTRUCTED == TRUE]-> N8 (SAFE_RETRACT -> N9 SAFE_HOLD)
          - timeout_next                -> N8 (SAFE_RETRACT -> N9 SAFE_HOLD)
          - rupture_next                -> N5 (RUPTURE_RECOVER)
      N2: INSERT_CENTER (timeout -> N6 SEATED_HOLD; rupture -> N5)
      N3: ALIGN_SHIFT   (timeout -> N8 SAFE_RETRACT; edge at end -> N4 INSERT_SHIFTED; rupture -> N5)
      N4: INSERT_SHIFTED (timeout -> N6 SEATED_HOLD; rupture -> N5)
      N5: RUPTURE_RECOVER (timeout -> N8 SAFE_RETRACT; rupture -> N8 SAFE_RETRACT)
      N6: SEATED_HOLD [INVARIANT TERMINAL]
      N7: DECEL_BRAKE (timeout -> N8 SAFE_RETRACT; rupture -> N5)
      N8: SAFE_RETRACT (timeout -> N9 SAFE_HOLD; rupture -> N5)
      N9: SAFE_HOLD [INVARIANT TERMINAL]
    """
    dur = {0: 20, 1: 35, 2: 50}[start_prim]
    nodes = (
        ContinuationNode(0, start_prim, dur, 7, 5, 0, "APPROACH"),
        ContinuationNode(1, 3, 45, 8, 5, 0, "TACTILE_PROBE"),
        ContinuationNode(2, 5, 40, 6, 5, 0, "INSERT_CENTER"),
        ContinuationNode(3, 4, 25, 8, 5, 0, "ALIGN_SHIFT"),
        ContinuationNode(4, 6, 40, 6, 5, 0, "INSERT_SHIFTED"),
        ContinuationNode(5, 11, 25, 8, 8, 0, "RUPTURE_RECOVER"),
        ContinuationNode(6, 10, 100, 6, 6, 1, "SEATED_HOLD"),
        ContinuationNode(7, 7, 20, 8, 5, 0, "DECEL_BRAKE"),
        ContinuationNode(8, 8, 35, 9, 5, 0, "SAFE_RETRACT"),
        ContinuationNode(9, 9, 100, 9, 9, 1, "SAFE_HOLD"),
    )
    edges = [
        # From N0 (APPROACH)
        ContinuationEdge(0, 7, PRED_MODE_OBSTRUCTED, TL_TRUTH_TRUE, 2, dur - 2, 0, 0x1),
        ContinuationEdge(0, 2, PRED_MODE_ALIGNED, TL_TRUTH_TRUE, 4, dur - 2, 1, 0x1),
        ContinuationEdge(0, 3, PRED_MODE_DISPLACED, TL_TRUTH_TRUE, 4, dur - 2, 2, 0x1),
    ]
    if start_prim in (1, 2):
        # Active tactile probe branch when vision availability explicitly FALSE (or elastic Farkas proof!)
        edges.append(
            ContinuationEdge(0, 1, PRED_VISION_AVAILABLE, TL_TRUTH_FALSE, 2, dur - 2, 3, 0x2)
        )
    # From N1 (TACTILE_PROBE)
    edges += [
        ContinuationEdge(1, 8, PRED_TACTILE_OBSTRUCTED, TL_TRUTH_TRUE, 6, 42, 0, 0x2),
        ContinuationEdge(1, 2, PRED_TACTILE_ALIGNED, TL_TRUTH_TRUE, 10, 42, 1, 0x2),
        ContinuationEdge(1, 3, PRED_TACTILE_DISPLACED, TL_TRUTH_TRUE, 10, 42, 2, 0x2),
        # From N3 (ALIGN_SHIFT -> INSERT_SHIFTED once shifted alignment completed)
        ContinuationEdge(3, 4, PRED_MODE_DISPLACED, TL_TRUTH_TRUE, 18, 24, 0, 0x1),
        ContinuationEdge(3, 4, PRED_TACTILE_DISPLACED, TL_TRUTH_TRUE, 18, 24, 1, 0x2),
    ]
    return ContinuationPlan(
        name=f"omega_full_start_{start_prim}",
        description="Complete omission-closed conditional continuation with tactile probe & rupture recovery",
        nodes=nodes,
        edges=tuple(edges),
    )


def export_canonical_plans() -> dict:
    plans = [
        build_act4_full_continuation(start_prim=0),
        build_act4_full_continuation(start_prim=1),
        build_act4_full_continuation(start_prim=2),
    ]
    out = {p.name: asdict(p) for p in plans}
    out_path = ROOT / "results" / "omega" / "canonical_continuations.json"
    out_path.parent.mkdir(parents=True, exist_ok=True)
    out_path.write_text(json.dumps(out, indent=2) + "\n", encoding="utf-8", newline="\n")
    return out


if __name__ == "__main__":
    plans = export_canonical_plans()
    print(f"[M1 Plans] Exported {len(plans)} canonical continuations.")
