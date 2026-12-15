use super::*;
record!(Node {
    primitive: u16,
    parameters: u16,
    duration: u16,
    first: u16,
    count: u16,
    timeout: u16,
    rupture: u16,
    terminal: u8,
    reserved: u8
});
record!(Edge {
    predicate: u16,
    target: u16,
    contract: u32,
    earliest: u16,
    latest: u16,
    precedence: u8,
    truth: u8,
    reserved: u16
});
#[repr(C)]
#[derive(Debug, Clone, Copy)]
pub struct Plan {
    pub n: u16,
    pub m: u16,
    pub root: u16,
    pub obligation: u16,
    pub nodes: [Node; 16],
    pub edges: [Edge; 48],
}
#[repr(C)]
#[derive(Debug, Clone, Copy)]
pub struct Certificate {
    pub library: u32,
    pub model: u32,
    pub entry: u16,
    pub terminal_mask: u16,
    pub id: u32,
    pub transition: [u16; 48],
    pub timeout: [u16; 16],
    pub rupture: [u16; 16],
    pub exported: Occupancy,
}
record!(Bounds {
    lo: [i64; 4],
    hi: [i64; 4]
});
record!(Budget {
    wcet: u32,
    sensors: u32,
    autonomy: u32,
    reserved: u32
});

const VERSION: u32 = 2;
const STRUCTURE: u32 = 4;
const CYCLE: u32 = 8;
const PRIMITIVE: u32 = 16;
const ENTRY: u32 = 32;
const SAFETY: u32 = 128;
const TRANSITION: u32 = 256;
const OMISSION: u32 = 512;
const TIMEOUT: u32 = 1024;
const RUPTURE: u32 = 2048;
const RESOURCE: u32 = 4096;
const REFINE: u32 = 8192;
const COVER: u32 = 32768;

pub fn tl_point_in_polytope(x: &[i64; 4], h: &Poly) -> bool {
    tl_bounds_in_polytope(&Bounds { lo: *x, hi: *x }, h)
}

pub fn tl_bounds_in_polytope(b: &Bounds, h: &Poly) -> bool {
    in_domain(h)
        && in_domain(&b.lo)
        && in_domain(&b.hi)
        && (0..4).all(|i| b.lo[i] <= b.hi[i])
        && H.iter().zip(h).all(|(row, &limit)| {
            row.iter()
                .enumerate()
                .map(|(i, &a)| a * if a < 0 { b.lo[i] } else { b.hi[i] })
                .sum::<i64>()
                <= limit
        })
}
impl Node {
    fn edges(&self) -> core::ops::Range<usize> {
        self.first as usize..self.first as usize + self.count as usize
    }
    fn contract(&self) -> &'static Primitive {
        &PRIMS[self.primitive as usize]
    }
}
fn closure(mut rows: [u16; 16], n: usize) -> [u16; 16] {
    for k in 0..n {
        let via = rows[k];
        for row in &mut rows[..n] {
            if *row & (1 << k) != 0 {
                *row |= via
            }
        }
    }
    rows
}

/// Returns (verification reasons, full reachable mask). Normal cycles exclude
/// rupture hops and terminal self-holds. Full reachability includes both.
pub fn tl_verify_proposal(
    p: &Plan,
    c: &Certificate,
    b: &Bounds,
    budget: &Budget,
    active: Option<&Occupancy>,
) -> (u32, u16) {
    let mut r = if c.library != 2 || c.model != 2 {
        VERSION
    } else {
        0
    };
    if p.n == 0 || p.n > 16 || p.m > 48 || p.root >= p.n {
        return (r | STRUCTURE, 0);
    }
    let n = p.n as usize;
    let nodes = &p.nodes[..n];
    for (i, u) in nodes.iter().enumerate() {
        if u.count > 4
            || u.edges().end > p.m as usize
            || u.timeout >= p.n
            || u.rupture >= p.n
            || u.duration == 0
        {
            r |= STRUCTURE
        }
        if let Some(pc) = PRIMS.get(u.primitive as usize).filter(|_| u.parameters == 0) {
            if !(pc.min_ticks..=pc.max_ticks).contains(&u.duration) {
                r |= STRUCTURE
            }
            if pc.terminal != (u.terminal != 0) {
                r |= PRIMITIVE
            }
            if u.terminal != 0 && u.timeout as usize != i {
                r |= OMISSION
            }
            let h = &pc.poly;
            if !tl_polytope_subset_direct(&h[0], &h[1])
                || !tl_polytope_subset_direct(&h[1], &h[2])
                || !h[2..].iter().all(|x| tl_polytope_subset_direct(x, &SAFE))
            {
                r |= SAFETY
            }
        } else {
            r |= PRIMITIVE
        }
        if u.edges().end <= p.m as usize {
            for e in &p.edges[u.edges()] {
                if e.target >= p.n
                    || e.predicate >= 16
                    || e.earliest > e.latest
                    || e.latest > u.duration
                    || e.truth > 1
                    || u.terminal != 0
                {
                    r |= STRUCTURE
                }
            }
        }
    }
    if r & (STRUCTURE | PRIMITIVE) != 0 {
        return (r, 0);
    }
    let mut normal = [0u16; 16];
    let mut full = [0u16; 16];
    for (i, u) in nodes.iter().enumerate() {
        if u.terminal == 0 {
            normal[i] |= 1 << u.timeout
        }
        for e in &p.edges[u.edges()] {
            normal[i] |= 1 << e.target
        }
        full[i] = normal[i] | (1 << u.timeout) | (1 << u.rupture);
    }
    if closure(normal, n)
        .iter()
        .enumerate()
        .any(|(i, row)| row & (1 << i) != 0)
    {
        r |= CYCLE
    }
    let root = p.root as usize;
    let reach = closure(full, n)[root] | (1 << root);
    let root_pc = nodes[root].contract();
    if root_pc.requires_clearance {
        r |= OMISSION
    }
    if c.entry != nodes[root].primitive || !tl_bounds_in_polytope(b, &root_pc.poly[0]) {
        r |= ENTRY
    }

    // The C checker diagnoses invalid transient timeout proofs even off the
    // reachable subgraph. Terminal proof failures affect closure only.
    let mut proved = [false; 16];
    let mut ok = [false; 16];
    let mut horizon = [0u32; 16];
    for (i, u) in nodes.iter().enumerate() {
        let target = if u.terminal != 0 {
            i
        } else {
            u.timeout as usize
        };
        if !u.contract().requires_clearance && nodes[target].contract().requires_clearance {
            r |= OMISSION;
            continue;
        }
        proved[i] =
            tl_verify_transition_proof(u.primitive, nodes[target].primitive, 1, c.timeout[i]);
        if u.terminal == 0 && !proved[i] {
            r |= TIMEOUT
        }
    }
    for start in 0..n {
        let mut i = start;
        let mut ticks = 0;
        let mut valid = true;
        for _ in 0..n {
            let u = nodes[i];
            ticks += u.duration as u32;
            valid &= proved[i];
            if u.terminal != 0 {
                ok[start] = valid && u.timeout as usize == i;
                horizon[start] = ticks;
                break;
            }
            i = u.timeout as usize;
        }
    }
    if horizon[root] < budget.autonomy {
        r |= RESOURCE
    }
    let exported = &c.exported;
    if active.is_some_and(|a| !tl_occupancy_refines(exported, a)) {
        r |= REFINE
    }
    for (i, u) in nodes.iter().enumerate() {
        if reach & (1 << i) == 0 {
            continue;
        }
        if !ok[i] {
            r |= OMISSION
        }
        if u.terminal != 0 && (c.terminal_mask & (1u16 << u.primitive)) == 0 {
            r |= PRIMITIVE
        }
        for j in u.edges() {
            let edge = p.edges[j];
            let target = nodes[edge.target as usize];
            let allowed_orig = tl_predicate_allowed_origin(u32::from(edge.predicate));
            if allowed_orig == 0 || edge.contract != allowed_orig {
                r |= OMISSION
            }
            if target.contract().requires_clearance {
                let matches_mode = match target.primitive {
                    5 => matches!(edge.predicate, 0 | 3), // Center requires alignment.
                    4 | 6 => matches!(edge.predicate, 1 | 4), // Shift requires displacement.
                    _ => false,
                };
                if edge.truth != 1 || !matches_mode {
                    r |= OMISSION
                }
            }
            if !tl_verify_transition_proof(u.primitive, target.primitive, 0, c.transition[j]) {
                r |= TRANSITION
            }
        }
        let v = u.rupture as usize;
        if u.terminal == 0
            && (i == v
                || !ok[v]
                || !tl_verify_transition_proof(u.primitive, nodes[v].primitive, 2, c.rupture[i]))
        {
            r |= RUPTURE
        }
        let pc = u.contract();
        if pc.wcet > budget.wcet || pc.mask & !budget.sensors != 0 {
            r |= RESOURCE
        }
        // P0-4: Conservatively require BOTH transient buckets AND terminal box
        // to cover every reachable primitive's occupancy (holds for all t >= 0).
        if exported.active != 0
            && (!exported.buckets.iter().all(|&b| pc.occ.inside(b))
                || !pc.occ.inside(exported.terminal))
        {
            r |= COVER
        }
    }
    (r, reach)
}
