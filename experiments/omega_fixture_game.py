"""Paired, virtual-time host episodes. All distances are integer micrometres."""

import ctypes
import random
from dataclasses import dataclass

import c_kernel_bridge as k

METHODS = (
    "timelens_v1",
    "timelens_v1_cmd_buffer",
    "strong_simplex",
    "precomputed_funnel",
    "precomputed_funnel_auth",
    "omega_fixed_prefix",
    "omega_elastic_prefix",
    "omega_alt_obligations",
    "omega_full",
)
REGIMES = (
    "nominal_clean",
    "compute_delay_48ms",
    "vision_outage_probe",
    "brain_kill_pre_branch",
    "brain_kill_mid_maneuver",
    "guarded_shock_G",
    "adversarial_faults",
    "unmodeled_slip_negative_ctrl",
)
MENU = ((0, False), (1, False), (2, False), (1, True))
TARGET = [(p.z, p.vz, p.y) for p in k.PRIM]


def limit(v, lo, hi):
    return min(hi, max(lo, v))


def braking_margin_um(z, v):
    """Clearance above the rim after braking, including the Simplex reserve."""
    stopping = sum(max(0, -v - i * 45000) // 100 for i in range(1, 9))
    return z - 28000 - stopping - 3500


def classify_tactile(z_um, fz_tactile_mN, fy_tactile_mN):
    """Return a tactile predicate, or None (UNKNOWN) for ambiguous readings."""
    if z_um > 34000:
        return None
    if fz_tactile_mN >= 14500 and abs(fy_tactile_mN) <= 500:
        return 5
    if 12200 <= fz_tactile_mN <= 14200 and fy_tactile_mN >= 2200:
        return 4
    if z_um <= 31000 and fz_tactile_mN <= 11800 and abs(fy_tactile_mN) <= 800:
        return 3
    return None


@dataclass
class Plant:
    true_mode: int
    state: tuple = k.INITIAL
    unmodeled_slip: int = 0
    violations: int = 0
    finger_z: int | None = None

    def sense(self, noise=0):
        z, v, y, f = self.state
        if self.unmodeled_slip and z > 28000:
            f = 10000
        return z, v, y + noise, f

    def vision_roi(self, noise_um=0):
        # Overhead camera ROI measurement (slot center y_um + occlusion flag);
        # blind to post-capture unmodeled_slip, NEVER exposes categorical true_mode directly.
        occluded = self.true_mode == 2
        slot_y_meas = (12000 if self.true_mode == 1 else 0) + noise_um
        return slot_y_meas, occluded

    def tactile(self):
        # A sprung finger samples the original centreline independently of
        # the wrist. It stays extended against the rim during lateral travel.
        z = self.state[0] if self.finger_z is None else self.finger_z
        if z > 34000:
            return z, 10000, 0
        # Preloaded spring, with 1 mm of compliant travel.
        compression = limit(34000 - z, 0, 1000)
        if self.true_mode == 2:
            return z, 14800 + compression, 0
        if self.slot > 3500:
            return z, 12500 + compression, 2400 + compression
        return z, 10000, 0

    def step(self, cmd, disturbance=None):
        p, tz, vref, ty = cmd
        z, v, y, _ = self.state
        dz = tz - z
        if p in (9, 10, 4):
            vref = limit(4 * dz, -80000, 80000)
        elif p == 7:
            vref = 0
        elif p in (8, 11):
            vref = limit(4 * dz, -40000, 180000)
        elif p in (5, 6):
            vref = limit(5 * dz, -140000, 20000)
        elif p == 3:
            vref = limit(8 * dz, -90000, 20000)
        v += limit(vref - v, -45000, 45000)
        z += v // 100 if v >= 0 else -((-v) // 100)
        # Hold lateral coordinate during vertical extraction in recovery/retract below rim (z <= 32 mm)
        if p in (8, 11) and z <= 32000:
            ty = y
        y += limit(ty - y, -1200, 1200)
        if p == 3:
            self.finger_z = z
        elif p != 4:
            self.finger_z = None
        f = 10000
        if z <= 28000:
            pen = 28000 - z
            if self.true_mode == 2:
                f = 10000 + pen * 12
            else:
                err = abs(y - self.slot)
                f = 10000 + pen * 10 + err * 3 if err > 3500 else 12000 + pen // 4
        if disturbance == "shock":
            y, f = y + 17000, 24000
        elif disturbance == "slip":
            self.unmodeled_slip = 18000
        self.state = limit(z, 0, 150000), v, y, f
        self.violations += f > 45000

    @property
    def slot(self):
        return (12000 if self.true_mode == 1 else 0) + self.unmodeled_slip

    def seated(self, p):
        z, _, y, f = self.state
        return (
            p == 10 and self.true_mode != 2 and z <= 10000 and abs(y - self.slot) <= 3500 and f <= 35000
        )


def target(p):
    return (p, *TARGET[p])


class Baseline:
    """Common streaming trajectory. Buffer predicts 12 commands from the last mode.
    Simplex reserves braking distance to the rim and switches to a fixed backup.
    The funnel selects once from accepted vision and runs local state feedback."""

    def __init__(self, method):
        self.method = method
        self.backup = False
        self.queue = []
        self.branch = None

    def motion(self, t, mode, state):
        z, v, y, _ = state
        if t < 14:
            return target(0)
        if mode is None or mode == 2:
            self.backup = True
            return target(7)
        if mode == 1 and abs(y - 12000) > 100:
            return target(4)
        if z <= 9000 and abs(v) <= 20000:
            return (10, 4000, 0, 12000 * mode)
        return target(5 + mode)

    def command(self, t, state, mode, offline):
        z, v, y, f = state
        if self.method == 2:
            if (
                offline
                or f > 20000
                or (
                    braking_margin_um(z, v) <= 0
                    and (mode not in (0, 1) or abs(y - 12000 * mode) > 2500)
                )
            ):
                self.backup = True
        if self.method in (3, 4):
            if self.branch is None and mode is not None:
                self.branch = mode
            mode = self.branch
        if offline and self.method < 2 and not self.backup:
            if self.queue:
                return self.queue.pop(0)
            self.backup = True
        if self.backup:
            cmd = target(7 if v < 0 else 8 if z < 90000 or v > 30000 else 9)
            # Maintain lateral clearance while braking inside the slot.
            return (*cmd[:3], y) if z <= 35000 else cmd
        cmd = self.motion(t, mode, state)
        if self.method < 2 and not offline:
            # Precompute open-loop targets using the last observed branch only.
            self.queue = [cmd] * (12 if self.method else 1)
            if self.method and mode == 1 and cmd[0] == 4:
                n = max(0, (12000 - y + 1199) // 1200 - 1)
                self.queue[n:] = [target(6)] * (12 - n)
        return cmd


def episode(method, regime, seed, candidate, delay=None):
    rng = random.Random(seed)
    probe_rng = random.Random(seed + 100000)
    plant = Plant(rng.randrange(3))
    # regime 3 = pre-branch kill (t=10..30 ms, before first 48 ms vision frame arrives!)
    # regime 4 = mid-maneuver kill (t=380..500 ms, after branch resolution)
    kill = rng.randrange(1, 4) if regime == 3 else (rng.randrange(38, 51) if regime == 4 else 999)
    shock = rng.randrange(6, 11)
    delay = delay if delay is not None else (48 if regime in (1, 3) else 14)
    vision = regime != 2
    omega = method >= 5
    allow_elastic = method >= 6
    allow_probe = method >= 7
    full_nested = method == 8
    ex = k.executor() if omega else None
    base = Baseline(method)
    pol = k.policy()
    touch = False
    deadline = pol.age // k.MS
    admitted = vision and delay <= deadline
    reasons = {}
    invalid_attempts = unsafe_attempts = 0
    invalid = unsafe = calls = packets = 0
    if omega:
        a = k.admit(k.Request(delay, 20, vision, 1, allow_elastic, allow_probe))
        deadline, admitted, touch = a.deadline, bool(a.admitted), bool(a.probe)
        if admitted:
            # When tactile alternative is enabled, install the continuation with the Z3/Farkas
            # tactile branch armed on ELASTIC/CAUTIOUS so unexpected mid-flight vision loss
            # (pre-branch kill) can be discovered via local silence timeout without replanning!
            use_probe_branch = touch or (allow_probe and a.prefix == 1)
            pair = candidate.plans[3 if use_probe_branch else a.prefix]
            rc = k.install(ex, *pair, 1, None, k.START, None)
            if rc:
                raise RuntimeError(("install", rc))
        if regime == 6:
            for fault, bad in candidate.attacks:
                before = bytes(ex.plan), bytes(ex.cert), ex.generation
                rc = k.install(ex, *bad, ex.generation, None, k.START, None)
                reasons[fault] = rc
                unsafe_attempts += 1
                unsafe += rc == 0
                if rc and before != (bytes(ex.plan), bytes(ex.cert), ex.generation):
                    raise AssertionError("rejection changed active plan")

    mode = None
    pending = []
    degraded = unassured = aborted = False
    first_violation = first_unassured = first_evidence_ms = None
    branch_margin = None
    h = 0
    productive = True
    seq = 0
    status = k.Status()
    p = 9
    trace = []
    precontact = 0
    contact_seen = False
    last_vision_ms = None
    tactile_triggered = touch
    for t in range(210):
        now = k.START + t * 10 * k.MS
        state = plant.sense(rng.randint(-30, 30))
        if not contact_seen:
            precontact = (precontact * 1000003 + hash(state)) % (2**63 - 1)
        offline = t >= kill
        # Automatic local vision-silence timeout detection (150 ms with zero valid vision):
        # enables unexpected pre-branch outage recovery without any scripted outage flag!
        if (
            omega
            and allow_probe
            and admitted
            and not tactile_triggered
            and p == 1
            and last_vision_ms is None
            and t >= 15
        ):
            tactile_triggered = True
        # Vision frames every 30 ms until the branch is committed. Tactile
        # classification requires real contact. Availability is a separate bit.
        if (
            t % 3 == 0
            and not offline
            and vision
            and not tactile_triggered
            and (t == 0 or (admitted and p in (0, 1, 2, 4)))
        ):
            calls += 1
            slot_y_meas, occluded = plant.vision_roi(probe_rng.randint(-150, 150))
            vis_pred = 2 if occluded else (1 if abs(slot_y_meas) > 6000 else 0)
            pending.append((now + delay * k.MS, now, vis_pred))
        if tactile_triggered and t % 3 == 0:
            if p in (3, 4):
                z, fz, fy = plant.tactile()
                pred = classify_tactile(
                    z + probe_rng.randint(-30, 30),
                    fz + probe_rng.randint(-100, 100),
                    fy + probe_rng.randint(-100, 100),
                )
                if pred is not None:
                    pending.append((now + 20 * k.MS, now, pred))
            elif p == 1:
                pending.append((now + 20 * k.MS, now, 6))
        while pending and pending[0][0] <= now:
            delivery, capture, pred = pending.pop(0)
            if offline and pred < 3:
                continue
            # Four equal attack batches per seed, independent of branch duration.
            attacking = regime == 6 and capture < k.START + 120 * k.MS
            faults = candidate.sensor_faults if attacking else (None,)
            for fault in faults:
                seq += 1
                packets += 1
                ev = k.evidence(
                    ex.generation if omega else 1, seq, 0 if fault else pred, capture, delivery, fault
                )
                if omega:
                    rc = k.observe(ex, ev, delivery, None)
                else:
                    rc = k.evaluate(ev.token, pol, delivery)
                # Simplex (2) and Authenticated Funnel (4) share equal SipHash tag validation!
                if method in (2, 4) and ev.tag != k.tag(ev, *k.KEYS):
                    rc |= 64
                if fault:
                    reasons[fault] = rc
                    invalid_attempts += 1
                    invalid += rc == 0
                if not rc and admitted:
                    mode = ev.predicate
                    if pred < 3:
                        last_vision_ms = t * 10
                    if first_evidence_ms is None:
                        first_evidence_ms = t * 10
        if omega:
            out = k.tick(ex, k.State(state), now)
            cmd = out.primitive, out.z, out.vz, out.y
            if p in (5, 6) and out.primitive == 10:
                assert abs(state[1]) <= 20000 and k.inside(k.State(state), k.PRIM[10].entry)
            if out.kind == 3 and not full_nested:
                # The ABI always checks G. Ablate the recovery command at
                # the actuator boundary and latch the ordinary backup.
                aborted = True
            if aborted:
                base.backup = True
                cmd = base.command(t, state, None, True)
            degraded |= out.assurance == 1 and not aborted
            unassured |= out.assurance == 2 and not aborted
        else:
            cmd = base.command(t, state, mode, offline)
        if cmd[0] != p:
            if p in (0, 1, 2):
                branch_margin = braking_margin_um(*state[:2])
            trace.append((t, cmd[0]))
        p = cmd[0]
        plant.step(
            cmd, "shock" if regime == 5 and t == shock else "slip" if regime == 7 and t == 8 else None
        )
        contact_seen |= plant.state[0] <= 28000
        if plant.violations and first_violation is None:
            first_violation = t
        if unassured and first_unassured is None:
            first_unassured = t
        if offline:
            productive &= p in (0, 1, 2, 3, 4, 5, 6) and not plant.violations and not unassured
            h += 10 * productive
            # Stop credit at the same physical settle threshold for all methods.
            z, v, _, _ = plant.state
            if z <= 9000 and abs(v) <= 20000:
                productive = False
    if omega:
        k.inspect(ex, now, status)
        if not aborted:
            assert status.primitive == p
    safe = not plant.violations
    complete = safe and plant.seated(p)
    return {
        "seed": seed,
        "mode": plant.true_mode,
        "first_evidence_ms": first_evidence_ms,
        "branch_braking_margin_um": branch_margin,
        "deadline_ms": deadline,
        "slack_ms": (deadline - (20 if touch else delay)) if admitted else None,
        "admitted": admitted,
        "probe": tactile_triggered,
        "calls": calls,
        "bytes": packets * ctypes.sizeof(k.Evidence),
        "completed": complete,
        "obstruction_hold": safe and plant.true_mode == 2 and p == 9 and mode in (2, 5),
        "fallback": p in (7, 8, 9, 11),
        "violated": not safe,
        "degraded": degraded,
        "unassured": unassured,
        "invalid_evidence_attempts": invalid_attempts,
        "unsafe_cert_attempts": unsafe_attempts,
        "invalid_evidence_accepted": invalid,
        "unsafe_cert_accepted": unsafe,
        "reasons": reasons,
        "H_prod_ms": h if regime in (3, 4) else None,
        "precontact": precontact,
        "kill_ms": kill * 10 if regime in (3, 4) else None,
        "first_violation": first_violation,
        "first_unassured": first_unassured,
        "trace": trace,
    }
