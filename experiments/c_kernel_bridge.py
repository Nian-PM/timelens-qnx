"""Windows x64 bindings. Run directly for the ABI and canonical C test."""

import ctypes as C
from copy import deepcopy
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / "results/omega"
DLL = ROOT / "build/tl_omega.dll"
lib = C.CDLL(str(DLL))
MS, START = 10**6, 10**9
TL_OMEGA_LIBRARY_VERSION = 2
TL_OMEGA_MODEL_VERSION = 2
MAX_AGE = 150 * MS
MAX_TARGET = 60 * MS
KEYS = (0x544C4F4D45474130, 0x514E5838304B4559)
U, H, B, Q, I, L = C.c_uint32, C.c_uint16, C.c_uint8, C.c_uint64, C.c_int32, C.c_int64
P = C.POINTER


def struct(name, *groups):
    fields = [(field, typ) for typ, names in groups for field in names.split()]
    return type(name, (C.Structure,), {"_fields_": fields})


Token = struct(
    "Token",
    (U, "magic"),
    (H, "schema flags"),
    (Q, "obs_min obs_max state_min state_max"),
    (U, "calib session clock config"),
    (Q, "sources"),
)
Policy = struct("Policy", (Q, "age skew target sources"), (U, "calib session clock config"))
Evidence = struct(
    "Evidence",
    (Q, "generation sequence digest tag until"),
    (U, "predicate contract origin truth"),
    (Token, "token"),
)
Slot = struct(
    "Slot",
    (B, "present truth"),
    (H, "pad"),
    (U, "reason token_reason mask"),
    (Q, "generation sequence until observed digest"),
    (Token, "provenance"),
)
Store = struct("Store", (Q, "k0 k1"), (Policy, "policy"), (U, "mask pad"), (Slot * 16, "slots"))
State = struct("State", (L * 4, "x"))
Bounds = struct("Bounds", (L * 4, "lo hi"))
Budget = struct("Budget", (U, "wcet sensors autonomy pad"))
Box = struct("Box", (I, "left right bottom top"))
Occupancy = struct(
    "Occupancy", (U, "id"), (B, "active"), (B * 3, "pad"), (Box * 32, "buckets"), (Box, "terminal")
)
Node = struct("Node", (H, "primitive params duration first count timeout rupture"), (B, "terminal pad"))
Edge = struct(
    "Edge",
    (H, "predicate target"),
    (U, "contract"),
    (H, "early late"),
    (B, "priority truth"),
    (H, "pad"),
)
Plan = struct("Plan", (H, "count edges_n root obligations"), (Node * 16, "nodes"), (Edge * 48, "edges"))
Cert = struct(
    "Cert",
    (U, "library model"),
    (H, "entry terminals"),
    (U, "id"),
    (H * 48, "transition"),
    (H * 16, "timeout rupture"),
    (Occupancy, "occ"),
)
Executor = struct(
    "Executor",
    (Q, "generation"),
    (B, "active assurance"),
    (H, "node tick pad"),
    (U, "flags rejected accepted rejected_ev"),
    (Q, "last"),
    (Plan, "plan"),
    (Cert, "cert"),
    (Occupancy, "commitment"),
    (Budget, "budget"),
    (Store, "store"),
    (Bounds, "bounds"),
    (State, "state"),
)
Status = struct(
    "Status",
    (Q, "generation time commit autonomy"),
    (U, "unresolved flags"),
    (H, "obligations node primitive tick"),
    (B, "assurance terminal active pad"),
)
Command = struct(
    "Command",
    (L, "z vz y force"),
    (H, "node primitive prev"),
    (B, "assurance kind"),
    (U, "predicate flags"),
)
Request = struct("Request", (U, "vision_ms touch_ms"), (B, "vision touch elastic probe"))
Admission = struct(
    "Admission",
    (B, "admitted probe fallback pad"),
    (H, "prefix primitive"),
    (U, "deadline"),
    (I, "slack"),
    (U, "baseline"),
)
Poly = struct("Poly", (L * 12, "h"))
Primitive = struct(
    "Primitive",
    (H, "id"),
    (B, "terminal requires_clearance"),
    (H, "min_duration_ticks duration max_duration_ticks wcet"),
    (U, "mask extension"),
    (C.c_char_p, "name"),
    (Poly, "entry nominal guarded window timeout rupture"),
    (L, "z vz y force"),
    (Box, "box"),
)

# sizeof from MSVC /std:c11 against include/tl_continuation.h
for typ, size in [
    (Token, 64),
    (Policy, 48),
    (Evidence, 120),
    (Slot, 120),
    (Store, 1992),
    (Executor, 4424),
    (Status, 56),
    (Command, 48),
    (Plan, 1032),
    (Cert, 712),
    (Occupancy, 536),
    (Request, 12),
    (Admission, 20),
    (Primitive, 656),
    (Node, 16),
    (Edge, 16),
    (Box, 16),
    (State, 32),
    (Bounds, 64),
    (Budget, 16),
]:
    if C.sizeof(typ) != size:
        raise RuntimeError(f"{typ} ABI mismatch")


def bind(name, result, *args):
    fn = getattr(lib, "tl_" + name)
    fn.restype, fn.argtypes = result, args
    return fn


default_policy = bind("default_policy", None, P(Policy))
leaf = bind("leaf", None, P(Token), Q, U, U, U, U, Q)
evaluate = bind("evaluate", U, P(Token), P(Policy), Q)
tag = bind("evidence_compute_tag", Q, P(Evidence), Q, Q)
init = bind("executor_init", None, P(Executor), P(Budget), P(Policy), U, Q, Q)
bootstrap = bind("executor_bootstrap_safe_hold", U, P(Executor), P(State), Q)
install = bind("install", U, P(Executor), P(Plan), P(Cert), Q, P(Bounds), Q, P(Q))
observe = bind("observe", U, P(Executor), P(Evidence), Q, P(U))
query = bind("evidence_query", B, P(Store), U, Q, U, Q)
inspect = bind("inspect", None, P(Executor), Q, P(Status))
tick = bind("execute_tick", Command, P(Executor), P(State), Q)
admit = bind("joint_admit", Admission, P(Request))
occupancy = bind("compute_plan_occupancy", None, P(Plan), U, P(Occupancy))
refines = bind("occupancy_refines", I, P(Occupancy), P(Occupancy))
disjoint = bind("occupancy_disjoint", I, P(Occupancy), P(Occupancy))
inside = bind("point_in_polytope", I, P(State), P(Poly))
primitive = bind("get_primitive", P(Primitive), H)
PRIM = [primitive(i).contents for i in range(12)]
INITIAL = (118000, 0, 0, 10000)
DIAG = 0xFFFE


# The DLL zeroes sizeof(tl_executor) on init. Check both ends of the
# write against a padded allocation before passing any standalone executor.
def check_executor_size():
    size = C.sizeof(Executor)
    buf = (B * (size + 4096))()
    C.memset(buf, 0xA5, len(buf))
    init(C.cast(buf, P(Executor)), None, None, 3, *KEYS)
    if buf[size - 1] != 0 or any(v != 0xA5 for v in buf[size:]):
        raise RuntimeError("DLL executor size mismatch")


check_executor_size()


def policy():
    p = Policy()
    default_policy(p)
    p.age, p.skew, p.target = MAX_AGE, 30 * MS, MAX_TARGET
    p.sources, p.calib, p.session, p.clock, p.config = 1, 3, 1, 1, 1
    return p


def executor():
    ex = Executor()
    init(ex, Budget(80, 7, 80), policy(), 3, *KEYS)
    if bootstrap(ex, State(INITIAL), START) or ex.generation != 1:
        raise RuntimeError("bootstrap failed")
    return ex


def canonical():
    p = Plan(10, 9, 0, 1)
    c = Cert(TL_OMEGA_LIBRARY_VERSION, TL_OMEGA_MODEL_VERSION, 1, (1 << 9) | (1 << 10))
    for i, row in enumerate(
        [
            (1, 35, 0, 4, 7, 5),
            (3, 55, 4, 3, 8, 5),
            (5, 55, 7, 0, 6, 5),
            (4, 25, 7, 2, 8, 5),
            (6, 65, 9, 0, 6, 5),
            (11, 25, 9, 0, 8, 8),
            (10, 100, 9, 0, 6, 6),
            (7, 20, 9, 0, 8, 5),
            (8, 35, 9, 0, 9, 5),
            (9, 100, 9, 0, 9, 9),
        ]
    ):
        p.nodes[i] = Node(row[0], 0, *row[1:], int(i in (6, 9)))
        c.timeout[i] = c.rupture[i] = DIAG
    for i, row in enumerate(
        [
            (2, 7, 1, 2, 33, 0),
            (0, 2, 1, 4, 33, 1),
            (1, 3, 1, 4, 33, 2),
            (6, 1, 2, 2, 33, 3),
            (5, 8, 2, 6, 42, 0),
            (3, 2, 2, 10, 42, 1),
            (4, 3, 2, 10, 42, 2),
            (1, 4, 1, 18, 24, 0),
            (4, 4, 2, 18, 24, 1),
        ]
    ):
        p.edges[i] = Edge(*row, int(i != 3))
        c.transition[i] = 0 if i == 3 else DIAG
    return p, c


def proposal(prefix, probe=False):
    """Host timing windows for the 10 ms servo. Keep canonical() as the exact unit fixture."""
    p, c = canonical()
    root = p.nodes[0]
    root.primitive = c.entry = prefix
    root.duration = PRIM[prefix].duration
    root.count = 4 if probe else 3
    if probe and prefix != 1:
        raise ValueError("Farkas edge requires elastic approach")
    if not probe:
        p.nodes[3].count = 1
    for i in range(root.count):
        p.edges[i].early = (15, 30, 46)[prefix] if i != 3 else 33
        p.edges[i].late = root.duration
    # Allow the servo to enter the seated tube before switching to hold.
    p.nodes[2].duration = p.nodes[4].duration = 95
    p.nodes[1].duration = 80
    p.nodes[8].duration = 70
    for i in range(4, 7):
        p.edges[i].late = p.nodes[1].duration
    for node in p.nodes[:p.count]:
        pc = PRIM[node.primitive]
        if not pc.min_duration_ticks <= node.duration <= pc.max_duration_ticks:
            raise ValueError((pc.name, node.duration))
    return p, c


def evidence(gen, seq, pred, capture, delivery, fault=None):
    if delivery < capture:
        raise ValueError("delivery precedes capture")
    origin = 1 if pred < 3 else 2
    e = Evidence(
        gen,
        seq,
        0xABCDEF0123456789 ^ pred ^ (seq << 16),
        0,
        capture + MAX_AGE,
        pred,
        origin,
        origin,
        int(pred != 6),
    )
    leaf(
        e.token,
        capture - (300 * MS if fault == "stale" else 0),
        19 if fault == "calib" else 3,
        1,
        1,
        1,
        1,
    )
    e.tag = tag(e, *KEYS)
    if fault == "tampered":
        e.digest ^= 1
    return e


def mutate(pair, fault):
    p, c = deepcopy(pair)
    if fault == "omission":
        p.nodes[7].timeout = 7
    elif fault == "cycle":
        p.edges[1].target = 0
    elif fault == "diagonal":
        c.transition[3] = DIAG
    elif fault in ("encroach", "spoof"):
        c.id = 1
        occupancy(p, c.id, c.occ)
        for b in [*c.occ.buckets, c.occ.terminal]:
            b.right += 90000 if fault == "encroach" else -5000
    else:
        raise ValueError(fault)
    return p, c


if __name__ == "__main__":
    x = executor()
    plan, cert = canonical()
    assert install(x, plan, cert, 1, None, START, None) == 0
    assert observe(x, evidence(2, 1, 6, START, START), START, None) == 0
    for i in range(2):
        out = tick(x, State(INITIAL), START + i * 10 * MS)
    assert out.kind == 0
    out = tick(x, State((90000, -140000, 0, 10000)), START + 20 * MS)
    status = Status()
    inspect(x, START + 20 * MS, status)
    assert out.kind == 1 and status.primitive == 3
    assert query(x.store, 6, 2, 2, START + MAX_TARGET) == 0
    assert query(x.store, 6, 2, 2, START + MAX_TARGET + 1) == 2
    assert query(x.store, 6, 2, 1, START + 20 * MS) == 2
    print("ABI, live entry gate, signed FALSE, origin mask and query-time expiry OK")
