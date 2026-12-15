"""Paired host trials. Mirrored tools occupy horizontal 20 x 10 mm rectangles."""

import sys

sys.dont_write_bytecode = True
import hashlib
import json
import math
import random
from copy import deepcopy

import c_kernel_bridge as k
from omega_fixture_game import Plant


def world(local, arm, gap):
    box = deepcopy(local)
    if arm:
        for b in [*box.buckets, box.terminal]:
            b.left, b.right = gap - b.right, gap - b.left
    return box


def envelope(pair):
    p, c = pair
    c.id = 1
    k.occupancy(p, 1, c.occ)
    return c.occ


def attack(ex, pair, now, coordinated):
    old = bytes(ex.plan), bytes(ex.cert), bytes(ex.commitment), ex.generation, ex.node, ex.tick
    masks = {}
    for name, bit in (("encroach", 8192), ("spoof", 32768)):
        p, c = k.mutate(pair, name)
        if coordinated:
            assert bool(k.refines(c.occ, ex.commitment)) == (name == "spoof")
        else:
            # No occupancy channel in this baseline. Submit the same motion
            # replacement and discard its unconsumed envelope.
            c.occ.active = 0
        rc = k.install(ex, p, c, ex.generation, None, now, None)
        if coordinated:
            assert rc & bit and old == (
                bytes(ex.plan),
                bytes(ex.cert),
                bytes(ex.commitment),
                ex.generation,
                ex.node,
                ex.tick,
            )
        masks[name] = rc
    return masks


def trial(seed, coordinated):
    rng = random.Random(seed + 901)
    gap = rng.randint(41000, 105000)
    kill = rng.randint(16, 19)
    starts = (0, rng.randint(0, 2))
    arms = [k.executor(), k.executor()]
    plants = [Plant(1), Plant(1)]
    a = k.admit(k.Request(14, 20, 1, 1, 1, 1))
    assert a.admitted
    pairs = [k.proposal(a.prefix) for _ in arms]
    boxes = [world(envelope(pair), i, gap) for i, pair in enumerate(pairs)]
    allowed = bool(k.disjoint(*boxes))
    moving = allowed or not coordinated
    if not moving:
        # Preserve both existing invariant holds on joint dispatch refusal.
        pairs = [(deepcopy(x.plan), deepcopy(x.cert)) for x in arms]
        boxes = [world(envelope(pair), i, gap) for i, pair in enumerate(pairs)]
    attacks = []
    if coordinated:
        assert k.disjoint(*boxes)
    for ex, (p, c) in zip(arms, pairs):
        if coordinated:
            ex.commitment = c.occ
            # Contract the reserved vertical margin without changing x separation.
            for b in [*ex.commitment.buckets, ex.commitment.terminal]:
                b.top += 1000
            assert not k.refines(ex.commitment, c.occ)
            assert k.refines(c.occ, ex.commitment)
        else:
            c.occ.active = 0
        if k.install(ex, p, c, 1, None, k.START, None):
            raise RuntimeError("dispatch failed")
        attacks.append(attack(ex, (p, c), k.START, coordinated))
    minimum = gap - 20000
    contact = False
    pending = [None, None]
    for t in range(185):
        now = k.START + t * 10 * k.MS
        for i, (ex, plant) in enumerate(zip(arms, plants)):
            if t < starts[i]:
                continue
            if t == kill:
                # Already queued untrusted replacements, no network after kill.
                attacks.append(attack(ex, pairs[i], now, coordinated))
            if t < kill and (t - starts[i]) % 6 == 0:
                delivery = now + 14 * k.MS
                slot_y_meas, occluded = plant.vision_roi(rng.randint(-150, 150))
                vis_pred = 2 if occluded else (1 if abs(slot_y_meas) > 6000 else 0)
                ev = k.evidence(ex.generation, t + 1, vis_pred, now, delivery)
                pending[i] = delivery, ev
            if t < kill and pending[i] and pending[i][0] <= now:
                delivery, ev = pending[i]
                pending[i] = None
                if k.observe(ex, ev, delivery, None):
                    raise RuntimeError("valid evidence rejected")
            out = k.tick(ex, k.State(plant.sense(rng.randint(-30, 30))), now)
            plant.step((out.primitive, out.z, out.vz, out.y))
            if coordinated:
                occ = ex.commitment
                b = occ.buckets[t // 5] if t < 160 else occ.terminal
                z, _, y, _ = plant.state
                assert (
                    b.left <= y - 10000
                    and y + 10000 <= b.right
                    and b.bottom <= z - 5000
                    and z + 5000 <= b.top
                )
        (za, _, ya, _), (zb, _, yb, _) = [p.state for p in plants]
        dx = gap - ya - yb - 20000
        minimum = min(minimum, math.hypot(max(0, dx), max(0, abs(za - zb) - 10000)))
        contact |= dx <= 0 and abs(za - zb) <= 10000
    terminals = []
    for ex in arms:
        status = k.Status()
        k.inspect(ex, now, status)
        terminals.append(status.primitive)
        assert status.terminal and status.assurance == 0
    return {
        "seed": seed,
        "gap_um": gap,
        "kill_ms": kill * 10,
        "start_ticks": starts,
        "dispatched": moving,
        "collision": contact,
        "min_clearance_mm": minimum / 1000,
        "attack_masks": attacks,
        "terminals": terminals,
    }


def main():
    report = {
        "dll_sha256": hashlib.sha256(k.DLL.read_bytes()).hexdigest(),
        "model": "Host, mirrored 20 x 10 mm rectangles at tool z. Euclidean gap sampled every 10 ms including initial pose. Both fixtures displaced. Delay 14 ms. Active plans lose evidence during alignment. Overlap blocks joint dispatch. Attacks on both arms before motion and queued at kill. Baseline ignores occupancy metadata. Rejection counts use only commitment bits, excluding unrelated entry failures."
    }
    for coordinated, name in enumerate(("uncoordinated_after_kill", "omega_dual_arm_commitments")):
        rows = [trial(s, coordinated) for s in range(200)]
        masks = [m for r in rows for m in r["attack_masks"]]
        dispatched = sum(r["dispatched"] for r in rows)
        summary = {
            "trials": len(rows),
            "collisions": sum(r["collision"] for r in rows),
            "dispatched": dispatched,
            "availability_rate_pct": 100 * dispatched / len(rows),
            "min_clearance_mm": min(r["min_clearance_mm"] for r in rows),
            "moving_min_clearance_mm": min(r["min_clearance_mm"] for r in rows if r["dispatched"]),
            "attempts_per_attack": len(masks),
            "accepted_replacements": sum(rc == 0 for m in masks for rc in m.values()),
            "encroach_rejected": sum(bool(m["encroach"] & 8192) for m in masks),
            "spoof_rejected": sum(bool(m["spoof"] & 32768) for m in masks),
        }
        if coordinated:
            assert (
                summary["trials"] == 200 and summary["collisions"] == 0
                and summary["attempts_per_attack"] == 800
                and summary["encroach_rejected"] == summary["spoof_rejected"] == 800
            )
        print(name, summary)
        report[name] = {"summary": summary, "trials": rows}
    (k.OUT / "dual-arm-results.json").write_text(json.dumps(report, indent=2), encoding="utf8")


if __name__ == "__main__":
    main()
