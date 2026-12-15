/* TimeLens Omega — Certified Primitive Library, Polytope & Farkas Verifier,
 * and Multi-Device Occupancy Commitment Algebra (Pure Zero-Alloc C11).
 */

#include "tl_certificate.h"
#include <stddef.h>

const tl_primitive_contract *tl_get_primitive(uint16_t prim_id) {
    if (prim_id >= TL_PRIM_COUNT) {
        return NULL;
    }
    return &TL_PRIMITIVE_CONTRACTS[prim_id];
}

/* P1 #9: Explicit safe arithmetic domain check preventing signed int64_t overflow UB
 * (including INT64_MIN negation or multiplication overflow). */
static int val_in_domain(int64_t v) {
    return v >= -TL_STATE_ABS_MAX && v <= TL_STATE_ABS_MAX;
}

static int poly_in_domain(const tl_polytope *poly) {
    if (!poly) return 0;
    for (uint32_t r = 0; r < TL_POLY_FACES; ++r) {
        if (!val_in_domain(poly->h[r])) return 0;
    }
    return 1;
}

int tl_point_in_polytope(const tl_phys_state *st, const tl_polytope *poly) {
    if (!st || !poly_in_domain(poly)) {
        return 0;
    }
    for (uint32_t c = 0; c < TL_POLY_DIM; ++c) {
        if (!val_in_domain(st->x[c])) {
            return 0;
        }
    }
    for (uint32_t r = 0; r < TL_POLY_FACES; ++r) {
        int64_t dot = 0;
        for (uint32_t c = 0; c < TL_POLY_DIM; ++c) {
            dot += TL_H_MATRIX[r][c] * st->x[c];
        }
        if (dot > poly->h[r]) {
            return 0;
        }
    }
    return 1;
}

int tl_bounds_in_polytope(const tl_state_bounds *bounds, const tl_polytope *poly) {
    if (!bounds || !poly_in_domain(poly)) {
        return 0;
    }
    /* Ensure interval is non-empty (lo <= hi) and within overflow-free domain */
    for (uint32_t c = 0; c < TL_POLY_DIM; ++c) {
        if (!val_in_domain(bounds->lo[c]) || !val_in_domain(bounds->hi[c]) ||
            bounds->lo[c] > bounds->hi[c]) {
            return 0;
        }
    }
    /* Interval support function: max_{x in [lo, hi]} H[r] . x <= h[r] */
    for (uint32_t r = 0; r < TL_POLY_FACES; ++r) {
        int64_t worst = 0;
        for (uint32_t c = 0; c < TL_POLY_DIM; ++c) {
            int64_t coeff = TL_H_MATRIX[r][c];
            if (coeff > 0) {
                worst += coeff * bounds->hi[c];
            } else if (coeff < 0) {
                worst += coeff * bounds->lo[c];
            }
        }
        if (worst > poly->h[r]) {
            return 0;
        }
    }
    return 1;
}

int tl_polytope_subset_direct(const tl_polytope *a, const tl_polytope *b) {
    if (!poly_in_domain(a) || !poly_in_domain(b)) {
        return 0;
    }
    for (uint32_t r = 0; r < TL_POLY_FACES; ++r) {
        if (a->h[r] > b->h[r]) {
            return 0;
        }
    }
    return 1;
}

int tl_verify_farkas_witness(const tl_polytope *a,
                             const tl_polytope *b,
                             const tl_farkas_witness *w) {
    if (!poly_in_domain(a) || !poly_in_domain(b) || !w) {
        return 0;
    }
    /* Check algebraic Farkas conditions over exact integer arithmetic:
     *   1. Lambda[r][k] >= 0  (and bounded to avoid 64-bit overflow)
     *   2. sum_k Lambda[r][k] * H[k][c] == TL_FARKAS_SCALE * H[r][c]
     *   3. sum_k Lambda[r][k] * a->h[k] <= TL_FARKAS_SCALE * b->h[r]
     * Note: int64_t comfortably holds |Lambda| <= 65536 * |h| <= 1e7 -> <= 1e13 << 9e18.
     */
    for (uint32_t r = 0; r < TL_POLY_FACES; ++r) {
        int64_t lhs_b = 0;
        for (uint32_t k = 0; k < TL_POLY_FACES; ++k) {
            int32_t lam = w->lambda[r][k];
            if (lam < 0 || lam > (int32_t)(64 * TL_FARKAS_SCALE)) {
                return 0;
            }
            lhs_b += (int64_t)lam * a->h[k];
        }
        if (lhs_b > TL_FARKAS_SCALE * b->h[r]) {
            return 0;
        }
        for (uint32_t c = 0; c < TL_POLY_DIM; ++c) {
            int64_t lhs_h = 0;
            for (uint32_t k = 0; k < TL_POLY_FACES; ++k) {
                lhs_h += (int64_t)w->lambda[r][k] * TL_H_MATRIX[k][c];
            }
            if (lhs_h != TL_FARKAS_SCALE * TL_H_MATRIX[r][c]) {
                return 0;
            }
        }
    }
    return 1;
}

int tl_verify_transition_proof(uint16_t from_prim,
                               uint16_t to_prim,
                               uint8_t kind,
                               uint16_t proof_id) {
    if (from_prim >= TL_PRIM_COUNT || to_prim >= TL_PRIM_COUNT || kind > 2u) {
        return 0;
    }
    const tl_primitive_contract *src = &TL_PRIMITIVE_CONTRACTS[from_prim];
    const tl_primitive_contract *dst = &TL_PRIMITIVE_CONTRACTS[to_prim];
    const tl_polytope *exit_poly = NULL;
    uint8_t table_ok = 0;

    if (kind == 0u) {
        exit_poly = &src->exit_window;
        table_ok = TL_COMPAT_WINDOW[from_prim][to_prim];
    } else if (kind == 1u) {
        exit_poly = &src->exit_timeout;
        table_ok = TL_COMPAT_TIMEOUT[from_prim][to_prim];
    } else {
        exit_poly = &src->exit_rupture;
        table_ok = TL_COMPAT_RUPTURE[from_prim][to_prim];
    }

    if (!table_ok) {
        return 0;
    }

    if (proof_id == TL_PROOF_DIRECT_DIAG) {
        return tl_polytope_subset_direct(exit_poly, &dst->entry);
    }

    if (proof_id < TL_FARKAS_WITNESS_COUNT) {
        const tl_farkas_witness *w = &TL_FARKAS_WITNESSES[proof_id];
        if (w->from_prim != from_prim || w->to_prim != to_prim || w->kind != kind) {
            return 0;
        }
        return tl_verify_farkas_witness(exit_poly, &dst->entry, w);
    }

    return 0;
}

int tl_occ_box_subset(const tl_occ_box *inner, const tl_occ_box *outer) {
    if (!inner || !outer) {
        return 0;
    }
    /* Reject degenerate inverted boxes */
    if (inner->x_lo_um > inner->x_hi_um || inner->z_lo_um > inner->z_hi_um) {
        return 0;
    }
    if (outer->x_lo_um > outer->x_hi_um || outer->z_lo_um > outer->z_hi_um) {
        return 0;
    }
    return inner->x_lo_um >= outer->x_lo_um &&
           inner->x_hi_um <= outer->x_hi_um &&
           inner->z_lo_um >= outer->z_lo_um &&
           inner->z_hi_um <= outer->z_hi_um;
}

int tl_occ_box_disjoint(const tl_occ_box *a, const tl_occ_box *b) {
    if (!a || !b) {
        return 0;
    }
    /* Strict separation on either x or z axis (zero-touch separation) */
    if (a->x_hi_um < b->x_lo_um || b->x_hi_um < a->x_lo_um) {
        return 1;
    }
    if (a->z_hi_um < b->z_lo_um || b->z_hi_um < a->z_lo_um) {
        return 1;
    }
    return 0;
}

int tl_occupancy_refines(const tl_occupancy_commitment *candidate,
                         const tl_occupancy_commitment *committed) {
    if (!candidate || !committed) {
        return 0;
    }
    if (!committed->active) {
        return 1; /* No prior commitment constraint */
    }
    if (!candidate->active) {
        return 0; /* Cannot drop an active commitment */
    }
    for (uint32_t i = 0; i < TL_OCC_BUCKETS; ++i) {
        if (!tl_occ_box_subset(&candidate->buckets[i], &committed->buckets[i])) {
            return 0;
        }
    }
    return tl_occ_box_subset(&candidate->terminal_box, &committed->terminal_box);
}

int tl_occupancy_disjoint(const tl_occupancy_commitment *a,
                          const tl_occupancy_commitment *b) {
    if (!a || !b || !a->active || !b->active) {
        return 0;
    }
    for (uint32_t i = 0; i < TL_OCC_BUCKETS; ++i) {
        if (!tl_occ_box_disjoint(&a->buckets[i], &b->buckets[i])) {
            return 0;
        }
    }
    return tl_occ_box_disjoint(&a->terminal_box, &b->terminal_box);
}
