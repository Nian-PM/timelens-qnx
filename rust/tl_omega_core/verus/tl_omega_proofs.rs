//! TimeLens Omega — Machine-Checked Verus Formal Proofs
//!
//! Standalone Verus proof suite verifying the six foundational safety theorems
//! of the TimeLens Omega Physical Continuation Kernel:
//!   1. Fixed-Direction Polytope Containment Soundness (plus Interval Bounds Soundness)
//!   2. General Algebraic Farkas Witness Soundness (inductive algebraic proof)
//!   3. Omission Closure Soundness (total omission & arbitrary subset omission)
//!   4. Transactional Atomic `tl_install` Safety & Zero-Loss Rejection (including TOCTOU)
//!   5. Three-Valued Provenance Guard Soundness (Kleene logic & no default-to-false clearance)
//!   6. Dual-Arm Monotonic Commitment Refinement & Collision-Freedom
//!
//! The model uses mathematical integers and a single atomic commit point.

use vstd::prelude::*;

verus! {

pub const POLY_DIM: usize = 4;
pub const POLY_FACES: usize = 12;
pub const MAX_NODES: usize = 16;
pub const OCC_BUCKETS: usize = 32;

// ============================================================================
// Common Linear-Algebra & Polytope Specifications
// ============================================================================

/// Partial inner product: sum_{c = 0}^{d - 1} row[c] * x[c]
pub open spec fn dot_prefix(row: Seq<int>, x: Seq<int>, d: int) -> int
    decreases d,
{
    if d <= 0 {
        0
    } else {
        dot_prefix(row, x, d - 1) + row[d - 1] * x[d - 1]
    }
}

/// Full inner product over `row.len()` coordinates.
pub open spec fn dot(row: Seq<int>, x: Seq<int>) -> int {
    dot_prefix(row, x, row.len() as int)
}

/// Matrix well-formedness: `faces` rows, each of length `dim`.
pub open spec fn matrix_well_formed(h_mat: Seq<Seq<int>>, faces: int, dim: int) -> bool {
    h_mat.len() == faces &&
    forall|r: int| 0 <= r < faces ==> (#[trigger] h_mat[r]).len() == dim
}

/// Polytope membership: x in { x : H * x <= h }.
pub open spec fn in_polytope(x: Seq<int>, h_mat: Seq<Seq<int>>, h: Seq<int>) -> bool {
    h_mat.len() == h.len() &&
    forall|r: int| 0 <= r < h_mat.len() ==> (
        #[trigger] h_mat[r].len() == x.len() && dot(h_mat[r], x) <= h[r]
    )
}

/// Interval support function prefix: max_{x in [lo, hi]} sum_{c < d} row[c] * x[c]
pub open spec fn interval_max_dot_prefix(
    row: Seq<int>,
    lo: Seq<int>,
    hi: Seq<int>,
    d: int,
) -> int
    decreases d,
{
    if d <= 0 {
        0
    } else {
        let coeff = row[d - 1];
        let term = if coeff >= 0 { coeff * hi[d - 1] } else { coeff * lo[d - 1] };
        interval_max_dot_prefix(row, lo, hi, d - 1) + term
    }
}

pub open spec fn bounds_in_polytope(
    lo: Seq<int>,
    hi: Seq<int>,
    h_mat: Seq<Seq<int>>,
    h: Seq<int>,
) -> bool {
    lo.len() == hi.len() &&
    h_mat.len() == h.len() &&
    (forall|c: int| 0 <= c < lo.len() ==> lo[c] <= hi[c]) &&
    (forall|r: int| 0 <= r < h_mat.len() ==> (
        #[trigger] h_mat[r].len() == lo.len() &&
        interval_max_dot_prefix(h_mat[r], lo, hi, lo.len() as int) <= h[r]
    ))
}

pub open spec fn point_in_bounds(x: Seq<int>, lo: Seq<int>, hi: Seq<int>) -> bool {
    x.len() == lo.len() &&
    lo.len() == hi.len() &&
    forall|c: int| 0 <= c < x.len() ==> lo[c] <= x[c] && x[c] <= hi[c]
}

// ============================================================================
// THEOREM 1: Fixed-Direction Polytope Containment Soundness
// ============================================================================

/// Theorem 1: For any fixed-direction matrix H (12 x 4) and face vectors h_a, h_b,
/// componentwise h_a[r] <= h_b[r] implies {x : H x <= h_a} subseteq {x : H x <= h_b}.
pub proof fn theorem_1_fixed_direction_polytope_containment(
    h_mat: Seq<Seq<int>>,
    h_a: Seq<int>,
    h_b: Seq<int>,
)
    requires
        matrix_well_formed(h_mat, POLY_FACES as int, POLY_DIM as int),
        h_a.len() == POLY_FACES,
        h_b.len() == POLY_FACES,
        forall|r: int| 0 <= r < POLY_FACES ==> h_a[r] <= h_b[r],
    ensures
        forall|x: Seq<int>|
            x.len() == POLY_DIM && #[trigger] in_polytope(x, h_mat, h_a)
                ==> in_polytope(x, h_mat, h_b),
{
    assert forall|x: Seq<int>|
        x.len() == POLY_DIM && #[trigger] in_polytope(x, h_mat, h_a)
            implies in_polytope(x, h_mat, h_b)
    by {
        assert forall|r: int| 0 <= r < h_mat.len() implies (
            #[trigger] h_mat[r].len() == x.len() && dot(h_mat[r], x) <= h_b[r]
        ) by {
            assert(h_mat[r].len() == x.len());
            assert(dot(h_mat[r], x) <= h_a[r]);
            assert(h_a[r] <= h_b[r]);
        }
    }
}

/// Companion Lemma 1b: Interval-bounds containment soundness (justifies `tl_bounds_in_polytope`).
proof fn lemma_interval_max_dot_upper_bound(
    row: Seq<int>,
    x: Seq<int>,
    lo: Seq<int>,
    hi: Seq<int>,
    d: int,
)
    requires
        0 <= d <= row.len(),
        row.len() == x.len(),
        x.len() == lo.len(),
        lo.len() == hi.len(),
        forall|c: int| 0 <= c < d ==> lo[c] <= x[c] && x[c] <= hi[c],
    ensures
        dot_prefix(row, x, d) <= interval_max_dot_prefix(row, lo, hi, d),
    decreases d,
{
    if d > 0 {
        lemma_interval_max_dot_upper_bound(row, x, lo, hi, d - 1);
        let coeff = row[d - 1];
        let xv = x[d - 1];
        let lov = lo[d - 1];
        let hiv = hi[d - 1];
        assert(lov <= xv && xv <= hiv);
        if coeff >= 0 {
            assert(coeff * xv <= coeff * hiv) by (nonlinear_arith)
                requires coeff >= 0, xv <= hiv;
        } else {
            assert(coeff * xv <= coeff * lov) by (nonlinear_arith)
                requires coeff < 0, lov <= xv;
        }
    }
}

pub proof fn lemma_bounds_in_polytope_soundness(
    h_mat: Seq<Seq<int>>,
    h: Seq<int>,
    lo: Seq<int>,
    hi: Seq<int>,
)
    requires
        matrix_well_formed(h_mat, POLY_FACES as int, POLY_DIM as int),
        h.len() == POLY_FACES,
        lo.len() == POLY_DIM,
        hi.len() == POLY_DIM,
        bounds_in_polytope(lo, hi, h_mat, h),
    ensures
        forall|x: Seq<int>| point_in_bounds(x, lo, hi) ==> in_polytope(x, h_mat, h),
{
    assert forall|x: Seq<int>| point_in_bounds(x, lo, hi) implies in_polytope(x, h_mat, h) by {
        assert forall|r: int| 0 <= r < h_mat.len() implies (
            #[trigger] h_mat[r].len() == x.len() && dot(h_mat[r], x) <= h[r]
        ) by {
            assert(h_mat[r].len() == POLY_DIM);
            lemma_interval_max_dot_upper_bound(h_mat[r], x, lo, hi, POLY_DIM as int);
            assert(dot(h_mat[r], x) <= interval_max_dot_prefix(h_mat[r], lo, hi, POLY_DIM as int));
            assert(interval_max_dot_prefix(h_mat[r], lo, hi, POLY_DIM as int) <= h[r]);
        }
    }
}

// ============================================================================
// THEOREM 2: General Algebraic Farkas Witness Soundness Theorem
// ============================================================================

/// Weighted sum of matrix column `c` over rows `0..k`: sum_{j=0}^{k-1} lam[j] * H[j][c]
pub open spec fn sum_weighted_h_col(
    lam_row: Seq<int>,
    h_mat: Seq<Seq<int>>,
    c: int,
    k: int,
) -> int
    decreases k,
{
    if k <= 0 {
        0
    } else {
        sum_weighted_h_col(lam_row, h_mat, c, k - 1) + lam_row[k - 1] * h_mat[k - 1][c]
    }
}

/// Weighted sum of RHS vector `h` over rows `0..k`: sum_{j=0}^{k-1} lam[j] * h[j]
pub open spec fn sum_weighted_h(
    lam_row: Seq<int>,
    h: Seq<int>,
    k: int,
) -> int
    decreases k,
{
    if k <= 0 {
        0
    } else {
        sum_weighted_h(lam_row, h, k - 1) + lam_row[k - 1] * h[k - 1]
    }
}

/// Outer-sum over k of inner-sum over d: sum_{j=0}^{k-1} lam[j] * dot_prefix(H[j], x, d)
pub open spec fn sum_weighted_dot_prefix(
    lam_row: Seq<int>,
    h_mat: Seq<Seq<int>>,
    x: Seq<int>,
    k: int,
    d: int,
) -> int
    decreases k,
{
    if k <= 0 {
        0
    } else {
        sum_weighted_dot_prefix(lam_row, h_mat, x, k - 1, d)
            + lam_row[k - 1] * dot_prefix(h_mat[k - 1], x, d)
    }
}

/// Outer-sum over d of inner-sum over k: sum_{c=0}^{d-1} sum_weighted_h_col(lam, H, c, k) * x[c]
pub open spec fn dot_of_weighted_h_prefix(
    lam_row: Seq<int>,
    h_mat: Seq<Seq<int>>,
    x: Seq<int>,
    k: int,
    d: int,
) -> int
    decreases d,
{
    if d <= 0 {
        0
    } else {
        dot_of_weighted_h_prefix(lam_row, h_mat, x, k, d - 1)
            + sum_weighted_h_col(lam_row, h_mat, d - 1, k) * x[d - 1]
    }
}

/// Full Farkas witness validity predicate for 12x4 polytopes with positive integer scale D.
pub open spec fn farkas_witness_valid(
    h_mat: Seq<Seq<int>>,
    h_a: Seq<int>,
    h_b: Seq<int>,
    lambda: Seq<Seq<int>>,
    scale_d: int,
) -> bool {
    scale_d > 0 &&
    matrix_well_formed(h_mat, POLY_FACES as int, POLY_DIM as int) &&
    h_a.len() == POLY_FACES &&
    h_b.len() == POLY_FACES &&
    lambda.len() == POLY_FACES &&
    (forall|r: int| 0 <= r < POLY_FACES ==> (
        (#[trigger] lambda[r]).len() == POLY_FACES &&
        (forall|k: int| 0 <= k < POLY_FACES ==> lambda[r][k] >= 0) &&
        (forall|c: int| 0 <= c < POLY_DIM ==>
            #[trigger] sum_weighted_h_col(lambda[r], h_mat, c, POLY_FACES as int)
                == scale_d * h_mat[r][c]
        ) &&
        sum_weighted_h(lambda[r], h_a, POLY_FACES as int) <= scale_d * h_b[r]
    ))
}

/// Helper 2.1: Splitting the last coordinate out of `sum_weighted_dot_prefix` (induction on k).
proof fn lemma_sum_weighted_dot_step_d(
    lam_row: Seq<int>,
    h_mat: Seq<Seq<int>>,
    x: Seq<int>,
    k: int,
    d: int,
)
    requires
        0 <= k <= lam_row.len(),
        lam_row.len() == h_mat.len(),
        1 <= d <= x.len(),
        forall|j: int| 0 <= j < k ==> (#[trigger] h_mat[j]).len() >= d,
    ensures
        sum_weighted_dot_prefix(lam_row, h_mat, x, k, d)
            == sum_weighted_dot_prefix(lam_row, h_mat, x, k, d - 1)
                + sum_weighted_h_col(lam_row, h_mat, d - 1, k) * x[d - 1],
    decreases k,
{
    if k == 0 {
        assert(0 == 0 + 0 * x[d - 1]);
    } else {
        lemma_sum_weighted_dot_step_d(lam_row, h_mat, x, k - 1, d);
        let lam_last = lam_row[k - 1];
        let dp_prev = dot_prefix(h_mat[k - 1], x, d - 1);
        let h_last = h_mat[k - 1][d - 1];
        let x_last = x[d - 1];
        let col_prev = sum_weighted_h_col(lam_row, h_mat, d - 1, k - 1);

        assert(dot_prefix(h_mat[k - 1], x, d) == dp_prev + h_last * x_last);
        assert(lam_last * (dp_prev + h_last * x_last)
            == lam_last * dp_prev + (lam_last * h_last) * x_last) by (nonlinear_arith);
        assert((col_prev + lam_last * h_last) * x_last
            == col_prev * x_last + (lam_last * h_last) * x_last) by (nonlinear_arith);
    }
}

/// Helper 2.2: Base case d == 0 of `sum_weighted_dot_prefix` is 0 (induction on k).
proof fn lemma_sum_weighted_dot_zero_d(
    lam_row: Seq<int>,
    h_mat: Seq<Seq<int>>,
    x: Seq<int>,
    k: int,
)
    requires
        0 <= k <= lam_row.len(),
        lam_row.len() == h_mat.len(),
    ensures
        sum_weighted_dot_prefix(lam_row, h_mat, x, k, 0) == 0,
    decreases k,
{
    if k > 0 {
        lemma_sum_weighted_dot_zero_d(lam_row, h_mat, x, k - 1);
        assert(dot_prefix(h_mat[k - 1], x, 0) == 0);
        assert(lam_row[k - 1] * 0 == 0);
    }
}

/// Helper 2.3: Fubini double-sum interchange (induction on d, invoking Helper 2.1 over k).
proof fn lemma_fubini_weighted_dot(
    lam_row: Seq<int>,
    h_mat: Seq<Seq<int>>,
    x: Seq<int>,
    k: int,
    d: int,
)
    requires
        0 <= k <= lam_row.len(),
        lam_row.len() == h_mat.len(),
        0 <= d <= x.len(),
        forall|j: int| 0 <= j < k ==> (#[trigger] h_mat[j]).len() >= d,
    ensures
        sum_weighted_dot_prefix(lam_row, h_mat, x, k, d)
            == dot_of_weighted_h_prefix(lam_row, h_mat, x, k, d),
    decreases d,
{
    if d == 0 {
        lemma_sum_weighted_dot_zero_d(lam_row, h_mat, x, k);
    } else {
        lemma_fubini_weighted_dot(lam_row, h_mat, x, k, d - 1);
        lemma_sum_weighted_dot_step_d(lam_row, h_mat, x, k, d);
    }
}

/// Helper 2.4: Substituting Lambda * H == D * H yields D * dot_prefix(H[r], x, d) (induction on d).
proof fn lemma_dot_of_weighted_h_eq_scaled_dot(
    lam_row: Seq<int>,
    h_mat: Seq<Seq<int>>,
    x: Seq<int>,
    r: int,
    k: int,
    d: int,
    scale_d: int,
)
    requires
        0 <= r < h_mat.len(),
        0 <= k <= lam_row.len(),
        lam_row.len() == h_mat.len(),
        0 <= d <= x.len(),
        h_mat[r].len() >= d,
        forall|c: int| 0 <= c < d ==>
            #[trigger] sum_weighted_h_col(lam_row, h_mat, c, k) == scale_d * h_mat[r][c],
    ensures
        dot_of_weighted_h_prefix(lam_row, h_mat, x, k, d) == scale_d * dot_prefix(h_mat[r], x, d),
    decreases d,
{
    if d == 0 {
        assert(scale_d * 0 == 0);
    } else {
        lemma_dot_of_weighted_h_eq_scaled_dot(lam_row, h_mat, x, r, k, d - 1, scale_d);
        let prev_dp = dot_prefix(h_mat[r], x, d - 1);
        let h_rc = h_mat[r][d - 1];
        let x_c = x[d - 1];
        assert(sum_weighted_h_col(lam_row, h_mat, d - 1, k) == scale_d * h_rc);
        assert(scale_d * prev_dp + (scale_d * h_rc) * x_c
            == scale_d * (prev_dp + h_rc * x_c)) by (nonlinear_arith);
    }
}

/// Helper 2.5: Monotonicity of non-negative linear combination of inequalities (induction on k).
proof fn lemma_nonneg_weighted_sum_monotone(
    lam_row: Seq<int>,
    h_mat: Seq<Seq<int>>,
    h_a: Seq<int>,
    x: Seq<int>,
    k: int,
    dim: int,
)
    requires
        0 <= k <= lam_row.len(),
        lam_row.len() == h_mat.len(),
        h_a.len() == h_mat.len(),
        x.len() == dim,
        forall|j: int| #![trigger lam_row[j]] #![trigger h_mat[j]] 0 <= j < k ==> (
            lam_row[j] >= 0 &&
            h_mat[j].len() == dim &&
            dot_prefix(h_mat[j], x, dim) <= h_a[j]
        ),
    ensures
        sum_weighted_dot_prefix(lam_row, h_mat, x, k, dim) <= sum_weighted_h(lam_row, h_a, k),
    decreases k,
{
    if k > 0 {
        assert forall|j: int| #![trigger lam_row[j]] #![trigger h_mat[j]] 0 <= j < k - 1 implies (
            lam_row[j] >= 0 &&
            h_mat[j].len() == dim &&
            dot_prefix(h_mat[j], x, dim) <= h_a[j]
        ) by {
            assert(0 <= j < k);
            assert(h_mat[j].len() == dim);
        }
        lemma_nonneg_weighted_sum_monotone(lam_row, h_mat, h_a, x, k - 1, dim);
        let lam_j = lam_row[k - 1];
        let lhs_j = dot_prefix(h_mat[k - 1], x, dim);
        let rhs_j = h_a[k - 1];
        assert(lam_j >= 0 && lhs_j <= rhs_j);
        assert(lam_j * lhs_j <= lam_j * rhs_j) by (nonlinear_arith)
            requires lam_j >= 0, lhs_j <= rhs_j;
    }
}

/// Theorem 2: General Algebraic Farkas Witness Soundness Theorem.
/// If Lambda >= 0, Lambda * H == D * H, Lambda * h_a <= D * h_b with D > 0,
/// then for EVERY x satisfying H * x <= h_a, we have H * x <= h_b.
pub proof fn theorem_2_farkas_witness_soundness(
    h_mat: Seq<Seq<int>>,
    h_a: Seq<int>,
    h_b: Seq<int>,
    lambda: Seq<Seq<int>>,
    scale_d: int,
)
    requires
        farkas_witness_valid(h_mat, h_a, h_b, lambda, scale_d),
    ensures
        forall|x: Seq<int>|
            x.len() == POLY_DIM && #[trigger] in_polytope(x, h_mat, h_a)
                ==> in_polytope(x, h_mat, h_b),
{
    assert forall|x: Seq<int>|
        x.len() == POLY_DIM && #[trigger] in_polytope(x, h_mat, h_a)
            implies in_polytope(x, h_mat, h_b)
    by {
        assert forall|r: int| 0 <= r < h_mat.len() implies (
            #[trigger] h_mat[r].len() == x.len() && dot(h_mat[r], x) <= h_b[r]
        ) by {
            let lam_r = lambda[r];
            assert(lam_r.len() == POLY_FACES);
            assert(h_mat[r].len() == POLY_DIM);

            // Step 1: Fubini double-sum swap over k=0..12 and c=0..4
            lemma_fubini_weighted_dot(lam_r, h_mat, x, POLY_FACES as int, POLY_DIM as int);
            // Step 2: Substitute Lambda[r] * H == D * H[r]
            lemma_dot_of_weighted_h_eq_scaled_dot(
                lam_r, h_mat, x, r, POLY_FACES as int, POLY_DIM as int, scale_d,
            );
            // Step 3: Non-negative combination of dot(H[k], x) <= h_a[k]
            assert forall|j: int| #![trigger lam_r[j]] #![trigger h_mat[j]] 0 <= j < POLY_FACES implies (
                lam_r[j] >= 0 &&
                h_mat[j].len() == POLY_DIM &&
                dot_prefix(h_mat[j], x, POLY_DIM as int) <= h_a[j]
            ) by {
                assert(h_mat[j].len() == POLY_DIM);
                assert(dot(h_mat[j], x) <= h_a[j]);
            }
            lemma_nonneg_weighted_sum_monotone(
                lam_r, h_mat, h_a, x, POLY_FACES as int, POLY_DIM as int,
            );
            // Step 4: Chain D * dot(H[r], x) <= sum_k Lambda[r][k] * h_a[k] <= D * h_b[r]
            let dr = dot(h_mat[r], x);
            let hr = h_b[r];
            assert(scale_d * dr <= scale_d * hr);
            // Step 5: Cancel positive scale D > 0
            assert(dr <= hr) by (nonlinear_arith)
                requires scale_d > 0, scale_d * dr <= scale_d * hr;
        }
    }
}

// ============================================================================
// THEOREM 3: Omission Closure Soundness Theorem
// ============================================================================

/// Bounded continuation graph node.
pub struct ContNode {
    pub timeout_next: nat,
    pub is_invariant_terminal: bool,
    pub cond_targets: Seq<nat>,
    pub node_safe: bool,
}

/// Bounded continuation graph (`node_count <= MAX_NODES = 16`).
pub struct ContGraph {
    pub node_count: nat,
    pub root: nat,
    pub nodes: Seq<ContNode>,
}

/// Basic structural bounds of a continuation graph.
pub open spec fn graph_well_formed(g: ContGraph) -> bool {
    1 <= g.node_count <= MAX_NODES &&
    g.nodes.len() == g.node_count &&
    g.root < g.node_count &&
    forall|u: int| 0 <= u < g.node_count ==> (
        (#[trigger] g.nodes[u]).timeout_next < g.node_count &&
        (g.nodes[u].is_invariant_terminal ==> g.nodes[u].timeout_next == u) &&
        forall|e: int| 0 <= e < g.nodes[u].cond_targets.len() ==>
            g.nodes[u].cond_targets[e] < g.node_count
    )
}

/// Verifier omission-closure check (timeout-path witness):
/// Every reachable node satisfies `node_safe`; every reachable non-terminal node
/// has a strictly decreasing rank `< node_count` along `timeout_next`, and its
/// `timeout_next` is also reachable; terminal nodes have rank 0.
pub open spec fn omission_closure_verified(
    g: ContGraph,
    reachable: Seq<bool>,
    rank: Seq<nat>,
) -> bool {
    graph_well_formed(g) &&
    reachable.len() == g.node_count &&
    rank.len() == g.node_count &&
    reachable[g.root as int] &&
    forall|u: int| #![trigger g.nodes[u]] #![trigger rank[u]] 0 <= u < g.node_count && reachable[u] ==> (
        g.nodes[u].node_safe &&
        rank[u] < g.node_count &&
        (if g.nodes[u].is_invariant_terminal {
            rank[u] == 0 && g.nodes[u].timeout_next == u
        } else {
            let nxt = g.nodes[u].timeout_next as int;
            reachable[nxt] && rank[nxt] < rank[u]
        })
    )
}

/// Full DAG + omission-closure verification check:
/// In addition to timeout omission closure, every outgoing conditional edge from
/// a reachable non-terminal node stays within `reachable` and strictly decreases
/// the DAG topological rank (which holds for every DAG passing Check 1 + Check 6).
pub open spec fn full_dag_omission_closure_verified(
    g: ContGraph,
    reachable: Seq<bool>,
    rank: Seq<nat>,
) -> bool {
    omission_closure_verified(g, reachable, rank) &&
    forall|u: int| 0 <= u < g.node_count && reachable[u] && !(#[trigger] g.nodes[u]).is_invariant_terminal ==> (
        forall|e: int| 0 <= e < g.nodes[u].cond_targets.len() ==> ({
            let tgt = (#[trigger] g.nodes[u].cond_targets[e]) as int;
            reachable[tgt] && rank[tgt] < rank[u]
        })
    )
}

/// Step function when ALL optional conditional edges are erased (pure timeout fallback).
pub open spec fn step_all_erased(g: ContGraph, u: nat) -> nat {
    if g.nodes[u as int].is_invariant_terminal {
        u
    } else {
        g.nodes[u as int].timeout_next
    }
}

/// Execution trace after `steps` transitions with all optional edges erased.
pub open spec fn exec_all_erased(g: ContGraph, start: nat, steps: nat) -> nat
    decreases steps,
{
    if steps == 0 {
        start
    } else {
        step_all_erased(g, exec_all_erased(g, start, (steps - 1) as nat))
    }
}

/// Arbitrary omission/edge choice at step `t`:
///   - `None` => all optional edges erased/unresolved at this step -> take `timeout_next`
///   - `Some(e)` => optional conditional edge `e` survived erasure and fires (if valid index)
pub open spec fn step_under_omission(g: ContGraph, u: nat, choice: Option<nat>) -> nat {
    if g.nodes[u as int].is_invariant_terminal {
        u
    } else {
        match choice {
            Option::Some(e) => {
                if e < g.nodes[u as int].cond_targets.len() {
                    g.nodes[u as int].cond_targets[e as int]
                } else {
                    g.nodes[u as int].timeout_next
                }
            }
            Option::None => g.nodes[u as int].timeout_next,
        }
    }
}

/// Execution trace after `steps` transitions under an arbitrary per-step omission schedule `sched`.
pub open spec fn exec_under_omission(
    g: ContGraph,
    start: nat,
    sched: spec_fn(nat) -> Option<nat>,
    steps: nat,
) -> nat
    decreases steps,
{
    if steps == 0 {
        start
    } else {
        let prev = exec_under_omission(g, start, sched, (steps - 1) as nat);
        step_under_omission(g, prev, sched((steps - 1) as nat))
    }
}

/// Helper 3.1: Total omission execution preserves reachability & `node_safe` at every step.
proof fn lemma_all_erased_always_safe_and_reachable(
    g: ContGraph,
    reachable: Seq<bool>,
    rank: Seq<nat>,
    u: nat,
    steps: nat,
)
    requires
        omission_closure_verified(g, reachable, rank),
        u < g.node_count,
        reachable[u as int],
    ensures
        exec_all_erased(g, u, steps) < g.node_count,
        reachable[exec_all_erased(g, u, steps) as int],
        g.nodes[exec_all_erased(g, u, steps) as int].node_safe,
    decreases steps,
{
    if steps > 0 {
        lemma_all_erased_always_safe_and_reachable(g, reachable, rank, u, (steps - 1) as nat);
        let prev = exec_all_erased(g, u, (steps - 1) as nat);
        assert(prev < g.node_count && reachable[prev as int]);
        if !g.nodes[prev as int].is_invariant_terminal {
            let nxt = g.nodes[prev as int].timeout_next;
            assert(nxt < g.node_count && reachable[nxt as int]);
            assert(g.nodes[nxt as int].node_safe);
        }
    }
}

/// Helper 3.2: Once at an invariant terminal, total-omission execution stays there forever.
proof fn lemma_all_erased_terminal_invariant(
    g: ContGraph,
    u: nat,
    steps: nat,
)
    requires
        graph_well_formed(g),
        u < g.node_count,
        g.nodes[u as int].is_invariant_terminal,
    ensures
        exec_all_erased(g, u, steps) == u,
    decreases steps,
{
    if steps > 0 {
        lemma_all_erased_terminal_invariant(g, u, (steps - 1) as nat);
    }
}

/// Helper 3.3: Stepping from `u` for `s + 1` steps equals stepping from `step(u)` for `s` steps.
proof fn lemma_all_erased_shift(
    g: ContGraph,
    u: nat,
    steps: nat,
)
    ensures
        exec_all_erased(g, u, steps + 1) == exec_all_erased(g, step_all_erased(g, u), steps),
    decreases steps,
{
    if steps == 0 {
        assert(exec_all_erased(g, u, 0) == u);
        assert(exec_all_erased(g, u, 1) == step_all_erased(g, u));
    } else {
        lemma_all_erased_shift(g, u, (steps - 1) as nat);
        assert(exec_all_erased(g, u, steps + 1) == step_all_erased(g, exec_all_erased(g, u, steps)));
    }
}

/// Helper 3.4: From any reachable `u`, total omission reaches an invariant terminal within `rank[u]` steps.
proof fn lemma_all_erased_reaches_terminal_by_rank(
    g: ContGraph,
    reachable: Seq<bool>,
    rank: Seq<nat>,
    u: nat,
    steps: nat,
)
    requires
        omission_closure_verified(g, reachable, rank),
        u < g.node_count,
        reachable[u as int],
        steps >= rank[u as int],
    ensures
        exec_all_erased(g, u, steps) < g.node_count,
        g.nodes[exec_all_erased(g, u, steps) as int].is_invariant_terminal,
    decreases rank[u as int],
{
    if g.nodes[u as int].is_invariant_terminal {
        lemma_all_erased_terminal_invariant(g, u, steps);
    } else {
        let nxt = g.nodes[u as int].timeout_next;
        assert(reachable[nxt as int]);
        assert(rank[nxt as int] < rank[u as int]);
        assert(steps >= 1);
        lemma_all_erased_shift(g, u, (steps - 1) as nat);
        assert(step_all_erased(g, u) == nxt);
        lemma_all_erased_reaches_terminal_by_rank(g, reachable, rank, nxt, (steps - 1) as nat);
    }
}

/// Theorem 3a: Omission Closure Soundness (ALL optional conditional edges erased).
/// Starting from ANY reachable node `u`, erasing ALL optional conditional edges reaches
/// a certified invariant terminal within `<= node_count` transitions while maintaining
/// `node_safe` at EVERY step!
pub proof fn theorem_3a_omission_closure_all_erased(
    g: ContGraph,
    reachable: Seq<bool>,
    rank: Seq<nat>,
    u: nat,
)
    requires
        omission_closure_verified(g, reachable, rank),
        u < g.node_count,
        reachable[u as int],
    ensures
        // 1. Reaches a certified invariant terminal within <= node_count steps (specifically at rank[u] <= node_count)
        exists|k: nat| k <= g.node_count && (
            #[trigger] exec_all_erased(g, u, k) < g.node_count &&
            g.nodes[exec_all_erased(g, u, k) as int].is_invariant_terminal
        ),
        // 2. Specifically, at step == node_count (and all steps >= node_count), execution is in an invariant terminal
        forall|t: nat| t >= g.node_count ==> (
            #[trigger] exec_all_erased(g, u, t) < g.node_count &&
            g.nodes[exec_all_erased(g, u, t) as int].is_invariant_terminal
        ),
        // 3. `node_safe` holds at EVERY single step t >= 0
        forall|t: nat| (
            #[trigger] exec_all_erased(g, u, t) < g.node_count &&
            g.nodes[exec_all_erased(g, u, t) as int].node_safe
        ),
{
    let r_u = rank[u as int];
    assert(r_u < g.node_count);
    lemma_all_erased_reaches_terminal_by_rank(g, reachable, rank, u, r_u);
    assert(r_u <= g.node_count);

    assert forall|t: nat| t >= g.node_count implies (
        #[trigger] exec_all_erased(g, u, t) < g.node_count &&
        g.nodes[exec_all_erased(g, u, t) as int].is_invariant_terminal
    ) by {
        lemma_all_erased_reaches_terminal_by_rank(g, reachable, rank, u, t);
    }

    assert forall|t: nat| (
        #[trigger] exec_all_erased(g, u, t) < g.node_count &&
        g.nodes[exec_all_erased(g, u, t) as int].node_safe
    ) by {
        lemma_all_erased_always_safe_and_reachable(g, reachable, rank, u, t);
    }
}

/// Helper 3.5: Arbitrary-subset omission execution preserves reachability & `node_safe` at every step.
proof fn lemma_under_omission_always_safe_and_reachable(
    g: ContGraph,
    reachable: Seq<bool>,
    rank: Seq<nat>,
    u: nat,
    sched: spec_fn(nat) -> Option<nat>,
    steps: nat,
)
    requires
        full_dag_omission_closure_verified(g, reachable, rank),
        u < g.node_count,
        reachable[u as int],
    ensures
        exec_under_omission(g, u, sched, steps) < g.node_count,
        reachable[exec_under_omission(g, u, sched, steps) as int],
        g.nodes[exec_under_omission(g, u, sched, steps) as int].node_safe,
    decreases steps,
{
    if steps > 0 {
        lemma_under_omission_always_safe_and_reachable(
            g, reachable, rank, u, sched, (steps - 1) as nat,
        );
        let prev = exec_under_omission(g, u, sched, (steps - 1) as nat);
        let choice = sched((steps - 1) as nat);
        if !g.nodes[prev as int].is_invariant_terminal {
            match choice {
                Option::Some(e) => {
                    if e < g.nodes[prev as int].cond_targets.len() {
                        let tgt = g.nodes[prev as int].cond_targets[e as int];
                        assert(tgt < g.node_count && reachable[tgt as int]);
                        assert(g.nodes[tgt as int].node_safe);
                    } else {
                        let nxt = g.nodes[prev as int].timeout_next;
                        assert(nxt < g.node_count && reachable[nxt as int]);
                        assert(g.nodes[nxt as int].node_safe);
                    }
                }
                Option::None => {
                    let nxt = g.nodes[prev as int].timeout_next;
                    assert(nxt < g.node_count && reachable[nxt as int]);
                    assert(g.nodes[nxt as int].node_safe);
                }
            }
        }
    }
}

/// Helper 3.6: Terminal invariance under arbitrary omission schedule.
proof fn lemma_under_omission_terminal_invariant(
    g: ContGraph,
    u: nat,
    sched: spec_fn(nat) -> Option<nat>,
    steps: nat,
)
    requires
        graph_well_formed(g),
        u < g.node_count,
        g.nodes[u as int].is_invariant_terminal,
    ensures
        exec_under_omission(g, u, sched, steps) == u,
    decreases steps,
{
    if steps > 0 {
        lemma_under_omission_terminal_invariant(g, u, sched, (steps - 1) as nat);
    }
}

/// Helper 3.7: Shifting an omission schedule by 1 step.
pub open spec fn shift_sched(sched: spec_fn(nat) -> Option<nat>) -> spec_fn(nat) -> Option<nat> {
    |t: nat| sched(t + 1)
}

proof fn lemma_under_omission_shift(
    g: ContGraph,
    u: nat,
    sched: spec_fn(nat) -> Option<nat>,
    steps: nat,
)
    ensures
        exec_under_omission(g, u, sched, steps + 1)
            == exec_under_omission(
                g,
                step_under_omission(g, u, sched(0)),
                shift_sched(sched),
                steps,
            ),
    decreases steps,
{
    if steps == 0 {
        assert(exec_under_omission(g, u, sched, 0) == u);
        assert(exec_under_omission(g, u, sched, 1) == step_under_omission(g, u, sched(0)));
    } else {
        lemma_under_omission_shift(g, u, sched, (steps - 1) as nat);
        assert(shift_sched(sched)((steps - 1) as nat) == sched(steps));
        assert(exec_under_omission(g, u, sched, steps + 1)
            == step_under_omission(g, exec_under_omission(g, u, sched, steps), sched(steps)));
    }
}

/// Helper 3.8: Under ANY arbitrary omission/edge schedule, reaches terminal within `rank[u]` steps.
proof fn lemma_under_omission_reaches_terminal_by_rank(
    g: ContGraph,
    reachable: Seq<bool>,
    rank: Seq<nat>,
    u: nat,
    sched: spec_fn(nat) -> Option<nat>,
    steps: nat,
)
    requires
        full_dag_omission_closure_verified(g, reachable, rank),
        u < g.node_count,
        reachable[u as int],
        steps >= rank[u as int],
    ensures
        exec_under_omission(g, u, sched, steps) < g.node_count,
        g.nodes[exec_under_omission(g, u, sched, steps) as int].is_invariant_terminal,
    decreases rank[u as int],
{
    if g.nodes[u as int].is_invariant_terminal {
        lemma_under_omission_terminal_invariant(g, u, sched, steps);
    } else {
        let nxt = step_under_omission(g, u, sched(0));
        match sched(0) {
            Option::Some(e) => {
                if e < g.nodes[u as int].cond_targets.len() {
                    assert(nxt == g.nodes[u as int].cond_targets[e as int]);
                    assert(reachable[nxt as int] && rank[nxt as int] < rank[u as int]);
                } else {
                    assert(nxt == g.nodes[u as int].timeout_next);
                    assert(reachable[nxt as int] && rank[nxt as int] < rank[u as int]);
                }
            }
            Option::None => {
                assert(nxt == g.nodes[u as int].timeout_next);
                assert(reachable[nxt as int] && rank[nxt as int] < rank[u as int]);
            }
        }
        assert(steps >= 1);
        lemma_under_omission_shift(g, u, sched, (steps - 1) as nat);
        lemma_under_omission_reaches_terminal_by_rank(
            g, reachable, rank, nxt, shift_sched(sched), (steps - 1) as nat,
        );
    }
}

/// Theorem 3b: General Omission Closure Soundness under ANY arbitrary subset erasure at ANY step.
/// Starting from ANY reachable node `u` and erasing ANY arbitrary subset of conditional edges
/// at each step (modeled by an arbitrary adversarial schedule `sched`), bounded execution reaches
/// a certified invariant terminal within `<= node_count` transitions while maintaining `node_safe`
/// at EVERY single step!
pub proof fn theorem_3b_omission_closure_arbitrary_subset(
    g: ContGraph,
    reachable: Seq<bool>,
    rank: Seq<nat>,
    u: nat,
    sched: spec_fn(nat) -> Option<nat>,
)
    requires
        full_dag_omission_closure_verified(g, reachable, rank),
        u < g.node_count,
        reachable[u as int],
    ensures
        exists|k: nat| k <= g.node_count && (
            #[trigger] exec_under_omission(g, u, sched, k) < g.node_count &&
            g.nodes[exec_under_omission(g, u, sched, k) as int].is_invariant_terminal
        ),
        forall|t: nat| t >= g.node_count ==> (
            #[trigger] exec_under_omission(g, u, sched, t) < g.node_count &&
            g.nodes[exec_under_omission(g, u, sched, t) as int].is_invariant_terminal
        ),
        forall|t: nat| (
            #[trigger] exec_under_omission(g, u, sched, t) < g.node_count &&
            g.nodes[exec_under_omission(g, u, sched, t) as int].node_safe
        ),
{
    let r_u = rank[u as int];
    assert(r_u < g.node_count);
    lemma_under_omission_reaches_terminal_by_rank(g, reachable, rank, u, sched, r_u);
    assert(r_u <= g.node_count);

    assert forall|t: nat| t >= g.node_count implies (
        #[trigger] exec_under_omission(g, u, sched, t) < g.node_count &&
        g.nodes[exec_under_omission(g, u, sched, t) as int].is_invariant_terminal
    ) by {
        lemma_under_omission_reaches_terminal_by_rank(g, reachable, rank, u, sched, t);
    }

    assert forall|t: nat| (
        #[trigger] exec_under_omission(g, u, sched, t) < g.node_count &&
        g.nodes[exec_under_omission(g, u, sched, t) as int].node_safe
    ) by {
        lemma_under_omission_always_safe_and_reachable(g, reachable, rank, u, sched, t);
    }
}

// ============================================================================
// THEOREM 4: Transactional Atomic `tl_install` Safety & Zero-Loss Rejection
// ============================================================================

/// Candidate or active physical continuation plan with its entry polytope `entry_h`
/// and attached omission-closure witness `(reachable, rank)`.
pub struct ContinuationPlan {
    pub graph: ContGraph,
    pub entry_h: Seq<int>,
    pub reachable: Seq<bool>,
    pub rank: Seq<nat>,
}

pub open spec fn plan_omission_closed(p: ContinuationPlan) -> bool {
    full_dag_omission_closure_verified(p.graph, p.reachable, p.rank)
}

/// Trusted executor state at the atomic commit point.
pub struct ExecutorState {
    pub active_plan: ContinuationPlan,
    pub generation: nat,
    pub current_state: Seq<int>,
}

/// Complete transactional check bundle for `try_install`:
///   - `precheck_state`: state snapshot read BEFORE graph verification
///   - `old_exec.current_state`: live state read AT the atomic swap point (may have moved!)
///   - `aux_checks_ok`: version / primitive / resource / commitment checks
pub open spec fn install_checks_pass(
    old_exec: ExecutorState,
    proposal: ContinuationPlan,
    expected_gen: nat,
    h_mat: Seq<Seq<int>>,
    precheck_state: Seq<int>,
    aux_checks_ok: bool,
) -> bool {
    let precheck_ok = in_polytope(precheck_state, h_mat, proposal.entry_h);
    let graph_ok = plan_omission_closed(proposal);
    let cas_ok = old_exec.generation == expected_gen;
    let final_recheck_ok = in_polytope(old_exec.current_state, h_mat, proposal.entry_h);
    precheck_ok && graph_ok && aux_checks_ok && cas_ok && final_recheck_ok
}

/// Pure transactional model of `tl_install`: returns `(accepted, new_exec)`.
pub open spec fn try_install(
    old_exec: ExecutorState,
    proposal: ContinuationPlan,
    expected_gen: nat,
    h_mat: Seq<Seq<int>>,
    precheck_state: Seq<int>,
    aux_checks_ok: bool,
) -> (bool, ExecutorState) {
    if install_checks_pass(old_exec, proposal, expected_gen, h_mat, precheck_state, aux_checks_ok) {
        (
            true,
            ExecutorState {
                active_plan: proposal,
                generation: old_exec.generation + 1,
                current_state: old_exec.current_state,
            },
        )
    } else {
        (false, old_exec)
    }
}

/// Theorem 4: Transactional Atomic `tl_install` Safety & Zero-Loss Rejection Theorem.
pub proof fn theorem_4_transactional_install_safety(
    old_exec: ExecutorState,
    proposal: ContinuationPlan,
    expected_gen: nat,
    h_mat: Seq<Seq<int>>,
    precheck_state: Seq<int>,
    aux_checks_ok: bool,
)
    ensures
        ({
            let (accepted, new_exec) = try_install(
                old_exec, proposal, expected_gen, h_mat, precheck_state, aux_checks_ok,
            );
            let precheck_ok = in_polytope(precheck_state, h_mat, proposal.entry_h);
            let graph_ok = plan_omission_closed(proposal);
            let cas_ok = old_exec.generation == expected_gen;
            let final_recheck_ok = in_polytope(old_exec.current_state, h_mat, proposal.entry_h);

            // (1) If ANY check fails (including final entry recheck after state moved!),
            //     install rejects and `new_exec == old_exec` (zero guaranteed options lost!).
            ((!precheck_ok || !graph_ok || !aux_checks_ok || !cas_ok || !final_recheck_ok) ==> (
                !accepted &&
                new_exec == old_exec &&
                new_exec.active_plan == old_exec.active_plan &&
                new_exec.generation == old_exec.generation
            )) &&
            // (2) If install succeeds, generation increments by 1, active_plan is omission-closed,
            //     and current_state belongs to the closed entry polytope.
            (accepted ==> (
                new_exec.generation == old_exec.generation + 1 &&
                new_exec.active_plan == proposal &&
                plan_omission_closed(new_exec.active_plan) &&
                in_polytope(new_exec.current_state, h_mat, new_exec.active_plan.entry_h)
            )) &&
            (accepted == install_checks_pass(old_exec, proposal, expected_gen,
                h_mat, precheck_state, aux_checks_ok)) &&
            (plan_omission_closed(old_exec.active_plan) ==> plan_omission_closed(new_exec.active_plan))
        }),
{
}

/// Connect the atomic commit to the execution semantics for any omission schedule.
pub proof fn corollary_4a_installed_execution(
    old: ExecutorState, p: ContinuationPlan, expected: nat,
    h: Seq<Seq<int>>, pre: Seq<int>, aux: bool, u: nat,
    sched: spec_fn(nat) -> Option<nat>, t: nat,
)
    requires
        try_install(old, p, expected, h, pre, aux).0,
        u < p.graph.node_count, p.reachable[u as int],
    ensures ({
        let g = try_install(old, p, expected, h, pre, aux).1.active_plan.graph;
        let v = exec_under_omission(g, u, sched, t);
        v < g.node_count && g.nodes[v as int].node_safe &&
            (t >= g.node_count ==> g.nodes[v as int].is_invariant_terminal)
    }),
{
    theorem_4_transactional_install_safety(old, p, expected, h, pre, aux);
    theorem_3b_omission_closure_arbitrary_subset(p.graph, p.reachable, p.rank, u, sched);
}

/// Corollary 4b: TOCTOU State-Motion Rejection.
/// Even when pre-check passed, graph verification passed, auxiliary checks passed, and CAS matched,
/// if the physical state moved outside `proposal.entry_h` before the atomic commit point,
/// `try_install` rejects and preserves `old_exec` verbatim.
pub proof fn corollary_4b_toctou_state_motion_rejection(
    old_exec: ExecutorState,
    proposal: ContinuationPlan,
    expected_gen: nat,
    h_mat: Seq<Seq<int>>,
    precheck_state: Seq<int>,
)
    requires
        in_polytope(precheck_state, h_mat, proposal.entry_h),
        plan_omission_closed(proposal),
        old_exec.generation == expected_gen,
        !in_polytope(old_exec.current_state, h_mat, proposal.entry_h),
    ensures
        ({
            let (accepted, new_exec) = try_install(
                old_exec, proposal, expected_gen, h_mat, precheck_state, true,
            );
            !accepted && new_exec == old_exec
        }),
{
}

// ============================================================================
// THEOREM 5: Three-Valued Provenance Guard Soundness Theorem
// ============================================================================

#[derive(PartialEq, Eq, Structural)]
pub enum Truth {
    False,
    True,
    Unknown,
}

/// Conditional edge enablement predicate (Kleene 3-valued logic).
/// Notice `required_truth == Unknown` can never enable an edge, and `ev_truth == Unknown`
/// can never enable either a positive (`True`) or negative (`False`) clearance edge.
pub open spec fn edge_enabled(ev_truth: Truth, required_truth: Truth) -> bool {
    match required_truth {
        Truth::Unknown => false,
        Truth::True => ev_truth == Truth::True,
        Truth::False => ev_truth == Truth::False,
    }
}

/// Provenance-guarded evidence evaluation matching `tl_evidence_ingest` / `tl_evidence_query`.
pub open spec fn eval_evidence(
    token_ok: bool,
    gen_ok: bool,
    origin_ok: bool,
    tag_ok: bool,
    not_expired: bool,
    raw_truth: Truth,
) -> Truth {
    if token_ok && gen_ok && origin_ok && tag_ok && not_expired {
        raw_truth
    } else {
        Truth::Unknown
    }
}

/// Theorem 5: Three-Valued Provenance Guard Soundness Theorem.
pub proof fn theorem_5_three_valued_provenance_guard_soundness(
    token_ok: bool,
    gen_ok: bool,
    origin_ok: bool,
    tag_ok: bool,
    not_expired: bool,
    raw_truth: Truth,
    required_truth: Truth,
)
    ensures
        // (1) If ANY provenance check fails, eval_evidence strictly returns Unknown.
        ((!token_ok || !gen_ok || !origin_ok || !tag_ok || !not_expired) ==>
            eval_evidence(token_ok, gen_ok, origin_ok, tag_ok, not_expired, raw_truth) == Truth::Unknown),
        // (2) Whenever eval_evidence returns Unknown, edge_enabled is ALWAYS false
        //     (neither positive True nor negative False clearance edge can fire!).
        (eval_evidence(token_ok, gen_ok, origin_ok, tag_ok, not_expired, raw_truth) == Truth::Unknown ==>
            !edge_enabled(
                eval_evidence(token_ok, gen_ok, origin_ok, tag_ok, not_expired, raw_truth),
                required_truth,
            )),
        // (3) Contrapositive: firing ANY edge (including negative clearance required_truth == False)
        //     strictly requires ALL 5 provenance checks to pass AND raw_truth == required_truth != Unknown.
        (edge_enabled(
            eval_evidence(token_ok, gen_ok, origin_ok, tag_ok, not_expired, raw_truth),
            required_truth,
        ) ==> (
            token_ok && gen_ok && origin_ok && tag_ok && not_expired &&
            required_truth != Truth::Unknown &&
            raw_truth == required_truth
        )),
{
}

// ============================================================================
// THEOREM 6: Dual-Arm Monotonic Commitment Refinement Theorem
// ============================================================================

/// 2D workspace occupancy box `(x_lo, x_hi, z_lo, z_hi)`.
pub struct OccBox {
    pub x_lo: int,
    pub x_hi: int,
    pub z_lo: int,
    pub z_hi: int,
}

pub open spec fn box_valid(b: OccBox) -> bool {
    b.x_lo <= b.x_hi && b.z_lo <= b.z_hi
}

pub open spec fn point_in_box(px: int, pz: int, b: OccBox) -> bool {
    b.x_lo <= px && px <= b.x_hi &&
    b.z_lo <= pz && pz <= b.z_hi
}

/// Exact geometric box containment matching `tl_occ_box_subset`.
pub open spec fn box_subset(inner: OccBox, outer: OccBox) -> bool {
    box_valid(inner) &&
    box_valid(outer) &&
    inner.x_lo >= outer.x_lo &&
    inner.x_hi <= outer.x_hi &&
    inner.z_lo >= outer.z_lo &&
    inner.z_hi <= outer.z_hi
}

/// Strict separating-axis disjointness matching `tl_occ_box_disjoint`.
pub open spec fn box_disjoint(a: OccBox, b: OccBox) -> bool {
    a.x_hi < b.x_lo || b.x_hi < a.x_lo ||
    a.z_hi < b.z_lo || b.z_hi < a.z_lo
}

/// Multi-bucket occupancy commitment over `T` discrete time buckets plus terminal resting box.
pub struct OccupancyCommitment {
    pub active: bool,
    pub buckets: Seq<OccBox>,
    pub terminal_box: OccBox,
}

/// Monotonic commitment refinement O_new(t) subseteq O_old(t) matching `tl_occupancy_refines`.
pub open spec fn occ_refines(
    candidate: OccupancyCommitment,
    committed: OccupancyCommitment,
    t_buckets: nat,
) -> bool {
    candidate.active &&
    committed.active &&
    candidate.buckets.len() == t_buckets &&
    committed.buckets.len() == t_buckets &&
    (forall|i: int| 0 <= i < t_buckets ==>
        box_subset(#[trigger] candidate.buckets[i], committed.buckets[i])
    ) &&
    box_subset(candidate.terminal_box, committed.terminal_box)
}

/// Mutual spatial exclusion O_A(t) cap O_B(t) == empty matching `tl_occupancy_disjoint`.
pub open spec fn occ_disjoint(
    a: OccupancyCommitment,
    b: OccupancyCommitment,
    t_buckets: nat,
) -> bool {
    a.active &&
    b.active &&
    a.buckets.len() == t_buckets &&
    b.buckets.len() == t_buckets &&
    (forall|i: int| 0 <= i < t_buckets ==>
        box_disjoint(#[trigger] a.buckets[i], b.buckets[i])
    ) &&
    box_disjoint(a.terminal_box, b.terminal_box)
}

/// Helper 6.1: Box subset preserves strict separating-axis disjointness.
pub proof fn lemma_box_subset_preserves_disjoint(
    a_old: OccBox,
    b_old: OccBox,
    a_new: OccBox,
    b_new: OccBox,
)
    requires
        box_disjoint(a_old, b_old),
        box_subset(a_new, a_old),
        box_subset(b_new, b_old),
    ensures
        box_disjoint(a_new, b_new),
{
    if a_old.x_hi < b_old.x_lo {
        assert(a_new.x_hi <= a_old.x_hi && b_old.x_lo <= b_new.x_lo);
        assert(a_new.x_hi < b_new.x_lo);
    } else if b_old.x_hi < a_old.x_lo {
        assert(b_new.x_hi <= b_old.x_hi && a_old.x_lo <= a_new.x_lo);
        assert(b_new.x_hi < a_new.x_lo);
    } else if a_old.z_hi < b_old.z_lo {
        assert(a_new.z_hi <= a_old.z_hi && b_old.z_lo <= b_new.z_lo);
        assert(a_new.z_hi < b_new.z_lo);
    } else {
        assert(b_old.z_hi < a_old.z_lo);
        assert(b_new.z_hi <= b_old.z_hi && a_old.z_lo <= a_new.z_lo);
        assert(b_new.z_hi < a_new.z_lo);
    }
}

/// Helper 6.2: Disjoint boxes share zero physical workspace points (collision-freedom).
pub proof fn lemma_box_disjoint_implies_no_collision(a: OccBox, b: OccBox)
    requires
        box_disjoint(a, b),
    ensures
        forall|px: int, pz: int| !(point_in_box(px, pz, a) && point_in_box(px, pz, b)),
{
}

/// Helper 6.3: Refinement is transitive (supports multi-step asynchronous local replacements).
pub proof fn lemma_occ_refines_transitive(
    o1: OccupancyCommitment,
    o2: OccupancyCommitment,
    o3: OccupancyCommitment,
    t_buckets: nat,
)
    requires
        occ_refines(o1, o2, t_buckets),
        occ_refines(o2, o3, t_buckets),
    ensures
        occ_refines(o1, o3, t_buckets),
{
    assert forall|i: int| 0 <= i < t_buckets implies
        box_subset(#[trigger] o1.buckets[i], o3.buckets[i])
    by {
        assert(box_subset(o1.buckets[i], o2.buckets[i]));
        assert(box_subset(o2.buckets[i], o3.buckets[i]));
    }
}

/// Theorem 6: Dual-Arm Monotonic Commitment Refinement Theorem.
/// If O_A_old and O_B_old are mutually disjoint across all T buckets + terminal resting boxes,
/// and Arm A independently refines O_A_new subseteq O_A_old while Arm B independently refines
/// O_B_new subseteq O_B_old (even under simultaneous dual-planner death and total comms loss!),
/// then O_A_new and O_B_new remain mutually disjoint and collision-free across ALL buckets
/// and terminal resting boxes.
pub proof fn theorem_6_dual_arm_monotonic_commitment_refinement(
    o_a_old: OccupancyCommitment,
    o_b_old: OccupancyCommitment,
    o_a_new: OccupancyCommitment,
    o_b_new: OccupancyCommitment,
    t_buckets: nat,
)
    requires
        occ_disjoint(o_a_old, o_b_old, t_buckets),
        occ_refines(o_a_new, o_a_old, t_buckets),
        occ_refines(o_b_new, o_b_old, t_buckets),
    ensures
        occ_disjoint(o_a_new, o_b_new, t_buckets),
        // Geometric collision-freedom across every bucket and terminal resting box:
        forall|i: int, px: int, pz: int|
            0 <= i < t_buckets ==>
                !(#[trigger] point_in_box(px, pz, o_a_new.buckets[i]) &&
                  #[trigger] point_in_box(px, pz, o_b_new.buckets[i])),
        forall|px: int, pz: int|
            !(point_in_box(px, pz, o_a_new.terminal_box) &&
              point_in_box(px, pz, o_b_new.terminal_box)),
{
    assert forall|i: int| 0 <= i < t_buckets implies
        box_disjoint(#[trigger] o_a_new.buckets[i], o_b_new.buckets[i])
    by {
        assert(box_disjoint(o_a_old.buckets[i], o_b_old.buckets[i]));
        assert(box_subset(o_a_new.buckets[i], o_a_old.buckets[i]));
        assert(box_subset(o_b_new.buckets[i], o_b_old.buckets[i]));
        lemma_box_subset_preserves_disjoint(
            o_a_old.buckets[i],
            o_b_old.buckets[i],
            o_a_new.buckets[i],
            o_b_new.buckets[i],
        );
    }
    lemma_box_subset_preserves_disjoint(
        o_a_old.terminal_box,
        o_b_old.terminal_box,
        o_a_new.terminal_box,
        o_b_new.terminal_box,
    );

    assert forall|i: int, px: int, pz: int|
        0 <= i < t_buckets implies
            !(#[trigger] point_in_box(px, pz, o_a_new.buckets[i]) &&
              #[trigger] point_in_box(px, pz, o_b_new.buckets[i]))
    by {
        lemma_box_disjoint_implies_no_collision(o_a_new.buckets[i], o_b_new.buckets[i]);
    }
    lemma_box_disjoint_implies_no_collision(o_a_new.terminal_box, o_b_new.terminal_box);
}

/// Instantiation of Theorem 6 at TimeLens Omega's concrete bucket horizon `OCC_BUCKETS = 32`.
pub proof fn corollary_6b_dual_arm_32_buckets(
    o_a_old: OccupancyCommitment,
    o_b_old: OccupancyCommitment,
    o_a_new: OccupancyCommitment,
    o_b_new: OccupancyCommitment,
)
    requires
        occ_disjoint(o_a_old, o_b_old, OCC_BUCKETS as nat),
        occ_refines(o_a_new, o_a_old, OCC_BUCKETS as nat),
        occ_refines(o_b_new, o_b_old, OCC_BUCKETS as nat),
    ensures
        occ_disjoint(o_a_new, o_b_new, OCC_BUCKETS as nat),
{
    theorem_6_dual_arm_monotonic_commitment_refinement(
        o_a_old, o_b_old, o_a_new, o_b_new, OCC_BUCKETS as nat,
    );
}

} // verus!

fn main() {}
