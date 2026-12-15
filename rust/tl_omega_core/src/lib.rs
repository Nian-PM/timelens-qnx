#![no_std]
#![forbid(unsafe_code)]
//! Allocation-free reference for non-null C inputs. Optional prior occupancy
//! is represented by Option. Geometry checks reject out-of-domain inputs.
macro_rules! record {
 ($name:ident {$($key:ident:$ty:ty),* $(,)?})=>{
 #[repr(C)]
 #[derive(Clone,Copy,Debug,PartialEq,Eq,Default)]
 pub struct $name {$(pub $key:$ty),*}
 }
}
mod evidence;
mod proposal;
pub use evidence::*;
pub use proposal::*;

pub type Poly = [i64; 12];
pub const DIRECT: u16 = 0xfffe;
record!(Witness {
    from: u16,
    to: u16,
    kind: u8,
    reserved: [u8; 3],
    lambda: [[i32; 12]; 12]
});
#[repr(C)]
#[derive(Clone, Copy, Debug, PartialEq, Eq, Default)]
pub struct Rect(pub i32, pub i32, pub i32, pub i32);
record!(Occupancy {
    id: u32,
    active: u8,
    reserved: [u8; 3],
    buckets: [Rect; 32],
    terminal: Rect
});
struct Primitive {
    terminal: bool,
    requires_clearance: bool,
    min_ticks: u16,
    max_ticks: u16,
    wcet: u32,
    mask: u32,
    // entry, nominal, guarded, window, timeout, rupture
    poly: [Poly; 6],
    occ: Rect,
}
include!(concat!(env!("OUT_DIR"), "/tables.rs"));

pub const STATE_ABS_MAX: i64 = 10_000_000_000;

fn in_domain(values: &[i64]) -> bool {
    values
        .iter()
        .all(|v| (-STATE_ABS_MAX..=STATE_ABS_MAX).contains(v))
}

pub fn tl_polytope_subset_direct(a: &Poly, b: &Poly) -> bool {
    in_domain(a) && in_domain(b) && a.iter().zip(b).all(|(x, y)| x <= y)
}

pub fn tl_verify_farkas_witness(a: &Poly, b: &Poly, w: &Witness) -> bool {
    const D: i64 = 1024;
    if !in_domain(a) || !in_domain(b) {
        return false;
    }
    for (r, row) in w.lambda.iter().enumerate() {
        if row.iter().any(|&x| !(0..=65536).contains(&x)) {
            return false;
        }
        let weighted = |v: &Poly| {
            row.iter()
                .zip(v)
                .map(|(&l, &x)| i64::from(l) * x)
                .sum::<i64>()
        };
        if weighted(a) > D * b[r] {
            return false;
        }
        for (c, &coefficient) in H[r].iter().enumerate() {
            if weighted(&core::array::from_fn(|k| H[k][c])) != D * coefficient {
                return false;
            }
        }
    }
    true
}

pub fn tl_verify_transition_proof(from: u16, to: u16, kind: u8, id: u16) -> bool {
    let (i, j, k) = (from as usize, to as usize, kind as usize);
    if i >= 12 || j >= 12 || k >= 3 || COMPAT[k][i][j] == 0 {
        return false;
    }
    let (a, b) = (&PRIMS[i].poly[k + 3], &PRIMS[j].poly[0]);
    if id == DIRECT {
        return tl_polytope_subset_direct(a, b);
    }
    WITNESSES.get(id as usize).is_some_and(|w| {
        (w.from, w.to, w.kind) == (from, to, kind) && tl_verify_farkas_witness(a, b, w)
    })
}
impl Rect {
    fn inside(self, b: Self) -> bool {
        b.0 <= self.0
            && self.0 <= self.1
            && self.1 <= b.1
            && b.2 <= self.2
            && self.2 <= self.3
            && self.3 <= b.3
    }
    fn separate(self, b: Self) -> bool {
        self.1 < b.0 || b.1 < self.0 || self.3 < b.2 || b.3 < self.2
    }
}
impl Occupancy {
    fn boxes(&self) -> impl Iterator<Item = Rect> + '_ {
        self.buckets.iter().copied().chain([self.terminal])
    }
}
pub fn tl_occupancy_refines(a: &Occupancy, b: &Occupancy) -> bool {
    b.active == 0 || a.active != 0 && a.boxes().zip(b.boxes()).all(|(x, y)| x.inside(y))
}
pub fn tl_occupancy_disjoint(a: &Occupancy, b: &Occupancy) -> bool {
    a.active != 0 && b.active != 0 && a.boxes().zip(b.boxes()).all(|(x, y)| x.separate(y))
}

record!(Request {
    vision_ms: u32,
    tactile_ms: u32,
    vision: u8,
    tactile: u8,
    elastic: u8,
    probe: u8
});
record!(Admission {
    admitted: u8,
    probe: u8,
    fallback: u8,
    reserved: u8,
    prefix: u16,
    primitive: u16,
    deadline: u32,
    slack: i32,
    baseline: u32
});
pub fn tl_joint_admit(r: &Request) -> Admission {
    for (prefix, v, t) in [(0, 18, 0), (1, 55, 40), (2, 95, 45)] {
        if prefix > 0 && r.elastic == 0 {
            break;
        }
        let (deadline, cost, probe) = if r.vision != 0 && r.vision_ms <= v {
            (v, r.vision_ms, 0)
        } else if t > 0 && r.probe != 0 && r.tactile != 0 && r.tactile_ms <= t {
            (t, r.tactile_ms, 1)
        } else {
            continue;
        };
        return Admission {
            admitted: 1,
            prefix,
            primitive: if prefix == 2 && probe != 0 { 3 } else { prefix },
            probe,
            deadline,
            slack: (deadline - cost) as i32,
            baseline: 18,
            ..Default::default()
        };
    }
    Admission {
        fallback: 1,
        prefix: 3,
        primitive: 7,
        baseline: 18,
        ..Default::default()
    }
}
