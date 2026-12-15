use tl_omega_core::*;

// Reject accidental ABI drift before any FFI call.
const _: () = {
    use std::mem::size_of;
    assert!(size_of::<Plan>() == 1032);
    assert!(size_of::<Certificate>() == 712);
    assert!(size_of::<Bounds>() == 64);
    assert!(size_of::<Budget>() == 16);
    assert!(size_of::<Witness>() == 584);
    assert!(size_of::<Occupancy>() == 536);
    assert!(size_of::<Token>() == 64);
    assert!(size_of::<Evidence>() == 120);
    assert!(size_of::<Slot>() == 120);
    assert!(std::mem::offset_of!(Slot, provenance) == 56);
    assert!(size_of::<Store>() == 1992);
    assert!(size_of::<Request>() == 12);
    assert!(size_of::<Admission>() == 20);
};
mod c {
    use super::*;
    #[link(name = "tl_omega")]
    extern "C" {
        pub fn tl_point_in_polytope(x: &[i64; 4], h: &Poly) -> i32;
        pub fn tl_bounds_in_polytope(b: &Bounds, h: &Poly) -> i32;
        pub fn tl_polytope_subset_direct(a: &Poly, b: &Poly) -> i32;
        pub fn tl_verify_proposal(
            p: &Plan,
            c: &Certificate,
            b: &Bounds,
            r: &Budget,
            a: *const Occupancy,
            out: &mut u16,
        ) -> u32;
        pub fn tl_verify_transition_proof(a: u16, b: u16, k: u8, id: u16) -> i32;
        pub fn tl_verify_farkas_witness(a: &Poly, b: &Poly, w: &Witness) -> i32;
        pub fn tl_occupancy_refines(a: &Occupancy, b: &Occupancy) -> i32;
        pub fn tl_occupancy_disjoint(a: &Occupancy, b: &Occupancy) -> i32;
        pub fn tl_joint_admit(r: &Request) -> Admission;
        pub fn tl_evidence_compute_tag(e: &Evidence, k0: u64, k1: u64) -> u64;
        pub fn tl_evidence_ingest(
            s: &mut Store,
            e: &Evidence,
            g: u64,
            t: u64,
            out: &mut u32,
        ) -> u32;
        pub fn tl_evidence_query(s: &Store, p: u32, g: u64, m: u32, t: u64) -> u8;
    }
}
const SEED: u64 = 0x1204_0016_0030_2026;
struct Rng(u64);
impl Rng {
    fn next(&mut self) -> u64 {
        self.0 ^= self.0 << 13;
        self.0 ^= self.0 >> 7;
        self.0 ^= self.0 << 17;
        self.0
    }
    fn pick(&mut self, n: usize) -> usize {
        self.next() as usize % n
    }
}
fn occupancy(rect: Rect) -> Occupancy {
    Occupancy {
        active: 1,
        buckets: [rect; 32],
        terminal: rect,
        ..Default::default()
    }
}
const DURATIONS: [(u16, u16); 12] = [
    (15, 30),
    (25, 45),
    (35, 65),
    (30, 80),
    (15, 40),
    (30, 120),
    (30, 120),
    (15, 35),
    (25, 80),
    (10, 500),
    (10, 500),
    (15, 45),
];
fn duration(r: &mut Rng, primitive: u16) -> u16 {
    let (lo, hi) = DURATIONS[primitive as usize];
    lo + r.pick(usize::from(hi - lo + 1)) as u16
}
fn proposal(r: &mut Rng, i: usize) -> u32 {
    // Approach -> brake -> retract -> hold. Recovery goes via primitive 11.
    let mut p = Plan {
        n: 5,
        m: 1,
        root: 0,
        obligation: 0,
        nodes: [Node::default(); 16],
        edges: [Edge::default(); 48],
    };
    for (j, (primitive, timeout)) in [(r.pick(3) as u16, 1), (7, 2), (8, 3), (9, 3), (11, 2)]
        .into_iter()
        .enumerate()
    {
        p.nodes[j] = Node {
            primitive,
            duration: duration(r, primitive),
            timeout,
            rupture: if j == 4 {
                2
            } else if j == 3 {
                3
            } else {
                4
            },
            terminal: (j == 3) as u8,
            ..Default::default()
        };
    }
    p.nodes[0].count = 1;
    p.edges[0].target = 1;
    p.edges[0].predicate = 2; // TL_PRED_MODE_OBSTRUCTED (vision origin)
    p.edges[0].contract = 1;  // TL_ORIGIN_VISION
    let mut cert = Certificate {
        library: 2,
        model: 2,
        entry: p.nodes[0].primitive,
        terminal_mask: (1u16 << 9) | (1u16 << 10),
        id: 1,
        transition: [DIRECT; 48],
        timeout: [DIRECT; 16],
        rupture: [DIRECT; 16],
        exported: occupancy(Rect(-200000, 200000, -200000, 200000)),
    };
    let mut prior = cert.exported;
    let x = [100000 + r.pick(30000) as i64, 0, 0, 0];
    let mut bounds = Bounds { lo: x, hi: x };
    let mut budget = Budget {
        wcet: 1000,
        sensors: u32::MAX,
        ..Default::default()
    };
    let j = r.pick(5);
    let scenario = i % 32;
    match scenario {
        0 => p.n = [0, 17, u16::MAX][r.pick(3)],
        1 => p.m = 49,
        2 => p.root = r.pick(8) as u16,
        3 => p.nodes[j].primitive = r.next() as u16,
        4 => p.nodes[j].terminal ^= 1,
        5 => p.nodes[j].timeout = r.pick(7) as u16,
        6 => p.nodes[j].rupture = r.pick(7) as u16,
        7 => p.edges[0].truth = 2,
        8 => p.edges[0].target = r.pick(7) as u16,
        9 => p.nodes[j].first = u16::MAX,
        10 => cert.transition[0] = 0,
        11 => cert.rupture[j] = u16::MAX,
        12 => cert.timeout[j] = 0,
        13 => bounds.lo[0] += 1,
        14 => budget.wcet = r.pick(80) as u32,
        15 => budget.autonomy = r.pick(2000) as u32,
        16 => cert.exported.terminal.1 = 0,
        17 => prior.buckets[r.pick(32)].2 = 1,
        18 => cert.exported.active = 0,
        19 => {
            cert.library = 0;
            p.nodes[j].duration = 0
        }
        20 => {
            p.n = 1 + r.pick(16) as u16;
            p.m = 48;
            p.root = r.pick(p.n as usize) as u16;
            for u in &mut p.nodes {
                u.primitive = r.pick(12) as u16;
                u.terminal = matches!(u.primitive, 9 | 10) as u8;
                u.duration = duration(r, u.primitive);
                u.first = r.pick(45) as u16;
                u.count = if u.terminal == 0 { r.pick(5) as u16 } else { 0 };
                u.timeout = r.pick(p.n as usize) as u16;
                u.rupture = r.pick(p.n as usize) as u16;
            }
            for e in &mut p.edges {
                e.target = r.pick(p.n as usize) as u16;
                e.predicate = r.pick(8) as u16;
                e.contract = r.pick(4) as u32;
                e.truth = r.pick(2) as u8;
            }
        }
        21 => {
            prior.active = 0;
            cert.exported.buckets[r.pick(32)] = Rect::default();
        }
        22..=24 => {
            let primitive = if scenario == 22 {
                5
            } else {
                4 + r.pick(3) as u16
            };
            p.nodes[1].primitive = primitive;
            p.nodes[1].duration = duration(r, primitive);
            p.nodes[0].timeout = 4;
            p.edges[0].truth = r.pick(2) as u8;
            p.edges[0].predicate = r.pick(6) as u16;
            p.edges[0].contract = tl_predicate_allowed_origin(u32::from(p.edges[0].predicate));
            if scenario == 22 {
                // Only the timeout path enters insertion.
                p.nodes[0].count = 0;
                p.nodes[0].timeout = 1;
            } else if scenario == 23 {
                p.root = 1;
                cert.entry = primitive;
            }
        }
        25 => {
            let (lo, hi) = DURATIONS[p.nodes[j].primitive as usize];
            p.nodes[j].duration = [lo - 1, hi + 1][r.pick(2)];
        }
        26 => {
            let axis = r.pick(4);
            bounds.lo[axis] = [i64::MIN, i64::MAX][r.pick(2)];
            bounds.hi[axis] = bounds.lo[axis];
        }
        27 => cert.model = 1,
        28 => p.edges[0].contract = 2, // Predicate 2 (vision) paired with tactile contract -> reject!
        29 => p.nodes[j].parameters = 99,
        30 => cert.terminal_mask = 0,
        _ => {}
    }
    let a = if r.pick(4) == 0 { None } else { Some(&prior) };
    let mut reach = u16::MAX;
    let reasons = unsafe {
        c::tl_verify_proposal(
            &p,
            &cert,
            &bounds,
            &budget,
            a.map_or(std::ptr::null(), std::ptr::from_ref),
            &mut reach,
        )
    };
    assert_eq!(
        tl_verify_proposal(&p, &cert, &bounds, &budget, a),
        (reasons, reach),
        "proposal {i}"
    );
    match scenario {
        21 => assert_eq!(reasons, 32768),
        22 => assert_eq!(reasons, 512),
        23 => assert_ne!(reasons & 512, 0),
        25 => assert_eq!(reasons, 4),
        26 => assert_eq!(reasons, 32),
        27 => assert_eq!(reasons, 2),
        28 => assert_eq!(reasons, 512),
        29 => assert_eq!(reasons, 16),
        30 => assert_eq!(reasons, 16),
        _ => {}
    }
    reasons
}

fn evidence(r: &mut Rng, i: usize) {
    // Isolate the first deadline reached by an otherwise valid observation.
    let (age, error, last_valid) = match i % 3 {
        0 => (50, 10, 1005), // state time
        1 => (15, 50, 1005), // observation age
        _ => (50, 50, 1010), // evidence validity
    };
    let mut s = Store {
        k0: r.next(),
        k1: r.next(),
        trusted: 3,
        policy: Policy {
            age,
            skew: 5,
            error,
            required: 3,
            ids: [3, 1, 1, 1],
        },
        slots: [Slot {
            truth: UNKNOWN,
            reason: 256,
            ..Default::default()
        }; 16],
        ..Default::default()
    };
    let mut cs = s;
    let now = 1000;
    let gen = r.next() | 1;
    let pred = r.pick(7) as u32;
    let orig = tl_predicate_allowed_origin(pred);
    let mut e = Evidence {
        generation: gen,
        sequence: 1,
        digest: r.next(),
        until: 1010,
        predicate: pred,
        contract: orig,
        origin: orig,
        truth: r.pick(3) as u32,
        token: Token {
            magic: 0x544c4e53,
            schema: 1,
            flags: 0,
            obs_min: 990,
            obs_max: 990,
            state_min: 995,
            state_max: 995,
            ids: s.policy.ids,
            sources: 3,
        },
        tag: 0,
    };
    for step in 0..3 {
        e.sequence = step + 1;
        let fault = if step == 0 && i.is_multiple_of(2) {
            0
        } else {
            r.pick(23)
        };
        match fault {
            1 => e.generation ^= 1,
            2 => e.sequence = 0,
            3 => {
                e.origin = 4;
                e.contract = 4;
            }
            4 => e.truth = 3,
            5 => e.until = 999,
            6 => e.token.flags = r.next() as u16,
            7 => e.token.ids[r.pick(4)] ^= 1,
            8 => e.token.sources = 1,
            9 => e.token.obs_min = 949,
            10 => e.token.obs_max = 1001,
            11 => e.token.state_max = 1011,
            12 => e.token.obs_min = 991,
            13 => e.predicate = 16,
            14 => e.token.flags = 1 << r.pick(12),
            15 => e.until = 1000,
            16 => e.token.magic = 0,
            20 => e.contract = 3,
            21 => {
                e.origin = 3;
                e.contract = 3;
            }
            22 => {
                e.origin = 2;
                e.contract = 2;
            }
            _ => {}
        }
        e.tag = tl_evidence_compute_tag(&e, s.k0, s.k1);
        assert_eq!(
            e.tag,
            unsafe { c::tl_evidence_compute_tag(&e, s.k0, s.k1) },
            "tag {i}/{step}"
        );
        if fault == 17 {
            e.digest ^= 1
        }
        let g = if fault == 18 {
            0
        } else if fault == 19 {
            gen ^ 2
        } else {
            gen
        };
        let mut token = u32::MAX;
        let cr = unsafe { c::tl_evidence_ingest(&mut cs, &e, g, now, &mut token) };
        assert_eq!(
            tl_evidence_ingest(&mut s, &e, g, now),
            (cr, token),
            "ingest {i}/{step}"
        );
        assert_eq!(s, cs, "store {i}/{step}");
        if step == 0 && matches!(fault, 20 | 21) {
            assert_eq!(cr, 8);
        }
        for (mask, time) in [
            (0, now),
            (3, now),
            (r.pick(8) as u32, now),
            (e.origin, last_valid),
            (0, last_valid + 1),
        ] {
            let truth = tl_evidence_query(&s, e.predicate, g, mask, time);
            if step == 0 && fault == 0 {
                assert_eq!(cr, 0);
                assert_eq!(
                    truth,
                    if mask & !e.origin != 0 || time > last_valid {
                        UNKNOWN
                    } else {
                        e.truth as u8
                    }
                );
            }
            assert_eq!(
                truth,
                unsafe { c::tl_evidence_query(&cs, e.predicate, g, mask, time) },
                "query {i}/{step}"
            );
        }
    }
}
fn geometry(r: &mut Rng, i: usize) {
    let value = [
        i64::MIN,
        i64::MAX,
        -STATE_ABS_MAX - 1,
        STATE_ABS_MAX + 1,
        -STATE_ABS_MAX,
        STATE_ABS_MAX,
        0,
    ][i % 7];
    let mut h = [STATE_ABS_MAX; 12];
    let mut x = [0; 4];
    let mut b = Bounds::default();
    let axis = r.pick(4);
    match r.pick(4) {
        0 => h[r.pick(12)] = value,
        1 => {
            x[axis] = value;
            b = Bounds { lo: x, hi: x };
        }
        2 => b.lo[axis] = value,
        _ => b.hi[axis] = value,
    }
    assert_eq!(
        tl_point_in_polytope(&x, &h) as i32,
        unsafe { c::tl_point_in_polytope(&x, &h) },
        "point {i}"
    );
    assert_eq!(
        tl_bounds_in_polytope(&b, &h) as i32,
        unsafe { c::tl_bounds_in_polytope(&b, &h) },
        "bounds {i}"
    );
    // Equal polytopes isolate domain rejection from containment failure.
    h[r.pick(12)] = value;
    let subset = tl_polytope_subset_direct(&h, &h);
    assert_eq!(
        subset as i32,
        unsafe { c::tl_polytope_subset_direct(&h, &h) },
        "subset {i}"
    );
    assert_eq!(subset, i % 7 >= 4);
}
const N: usize = 50_000;
#[test]
fn differential() {
    let mut r = Rng(SEED);
    let mut accepted = 0;
    let mut bits = 0;
    let mut valid = 0;
    for i in 0..N {
        let reasons = proposal(&mut r, i);
        accepted += usize::from(reasons == 0);
        bits |= reasons;
        evidence(&mut r, i);
        geometry(&mut r, i);

        let mut a: Poly = std::array::from_fn(|_| r.pick(2000000) as i64 - 1000000);
        let mut b = a.map(|x| x + r.pick(100) as i64);
        let mut w = WITNESSES[0];
        let j = r.pick(12);
        if i % 6 != 0 {
            w.lambda = [[0; 12]; 12];
            for k in 0..12 {
                w.lambda[k][k] = 1024
            }
        } else {
            b[8] = 10000000
        }
        match i % 6 {
            1 => w.lambda[j][r.pick(12)] = -1,
            2 => w.lambda[j][j] = 65537,
            3 => w.lambda[j][r.pick(12)] += 1,
            4 => b[j] = a[j] - 1,
            5 if r.pick(2) == 0 => {
                a[j] = [i64::MIN, i64::MAX, -STATE_ABS_MAX, STATE_ABS_MAX][r.pick(4)];
                b[j] = a[j];
            }
            _ => {}
        }
        let f = tl_verify_farkas_witness(&a, &b, &w);
        assert_eq!(
            f as i32,
            unsafe { c::tl_verify_farkas_witness(&a, &b, &w) },
            "Farkas {i}"
        );
        valid += usize::from(f);

        let (from, to, k, id) = if i < 12 * 12 * 3 * 3 {
            (
                (i % 12) as u16,
                (i / 12 % 12) as u16,
                (i / 144 % 3) as u8,
                [DIRECT, 0, u16::MAX][i / 432],
            )
        } else {
            (
                r.pick(14) as u16,
                r.pick(14) as u16,
                r.pick(4) as u8,
                [0, DIRECT, r.next() as u16][r.pick(3)],
            )
        };
        assert_eq!(
            tl_verify_transition_proof(from, to, k, id) as i32,
            unsafe { c::tl_verify_transition_proof(from, to, k, id) },
            "transition {i}"
        );

        let req = Request {
            vision_ms: r.pick(110) as u32,
            tactile_ms: r.pick(55) as u32,
            vision: r.pick(2) as u8,
            tactile: r.pick(2) as u8,
            elastic: r.pick(2) as u8,
            probe: r.pick(2) as u8,
        };
        assert_eq!(
            tl_joint_admit(&req),
            unsafe { c::tl_joint_admit(&req) },
            "admission {i}"
        );

        let x = r.pick(10000) as i32;
        let mut outer = occupancy(Rect(x, x + 100, -100, 100));
        let mut inner = occupancy(match i % 4 {
            0 => Rect(x + 101, x + 102, 0, 10),
            1 => Rect(x, x + 20, 101, 110),
            2 => Rect(x + 100, x + 120, -20, 0),
            _ => Rect(x + 1, x + 99, -80, 80),
        });
        let target = if i % 3 == 0 {
            &mut inner.terminal
        } else {
            &mut inner.buckets[r.pick(32)]
        };
        match r.pick(8) {
            0 => target.0 = target.1 + 1,
            1 => *target = outer.terminal,
            2 => outer.active = 0,
            3 => inner.active = 0,
            4 => target.3 = 101,
            _ => {}
        }
        assert_eq!(
            tl_occupancy_refines(&inner, &outer) as i32,
            unsafe { c::tl_occupancy_refines(&inner, &outer) },
            "refinement {i}"
        );
        assert_eq!(
            tl_occupancy_disjoint(&inner, &outer) as i32,
            unsafe { c::tl_occupancy_disjoint(&inner, &outer) },
            "disjoint {i}"
        );
    }
    assert!(accepted > 0 && accepted < N && valid > 0 && valid < N);
    println!("cases_per_family={N} accepted_proposals={accepted} proposal_reason_union={bits} valid_witnesses={valid} seed={SEED:#x}");
}
