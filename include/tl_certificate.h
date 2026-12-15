#ifndef TL_CERTIFICATE_H
#define TL_CERTIFICATE_H

/* TimeLens Omega — Proof-Carrying Composition Certificates & Multi-Device Commitments.
 *
 * Uses offline Z3-verified primitive contracts and explicit integer-scaled
 * Farkas containment witnesses (primitives/generated_contracts.h and
 * primitives/compatibility_table.h).
 */

#include "../primitives/compatibility_table.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define TL_MAX_NODES     16u
#define TL_MAX_EDGES     48u
#define TL_MAX_OUT_EDGES 4u

/* Fixed-point physical state x = [z_um, vz_um_s, y_um, fz_mN] */
typedef struct tl_phys_state {
    int64_t x[TL_POLY_DIM];
} tl_phys_state;

/* Conservative state-uncertainty interval [lo, hi] around current state */
typedef struct tl_state_bounds {
    int64_t lo[TL_POLY_DIM];
    int64_t hi[TL_POLY_DIM];
} tl_state_bounds;

/* Local resource budget reserved exclusively for the trusted executor */
typedef struct tl_resource_budget {
    uint32_t max_tick_wcet_us;
    uint32_t available_local_sensor_mask;
    uint32_t min_autonomy_ticks;
    uint32_t reserved;
} tl_resource_budget;

/* Multi-arm / multi-device conservative workspace occupancy commitment O_i(t)
 * over TL_OCC_BUCKETS discrete 50 ms buckets plus terminal resting box. */
typedef struct tl_occupancy_commitment {
    uint32_t   commitment_id;
    uint8_t    active;
    uint8_t    reserved[3];
    tl_occ_box buckets[TL_OCC_BUCKETS];
    tl_occ_box terminal_box;
} tl_occupancy_commitment;

/* Machine-checkable composition certificate carried alongside every proposal */
typedef struct tl_certificate {
    uint32_t library_version;
    uint32_t model_version;
    uint16_t entry_contract_prim;
    uint16_t terminal_contract_mask;
    uint32_t occupancy_commitment_id;
    /* Proof IDs: TL_PROOF_DIRECT_DIAG (0xFFFE) or index into TL_FARKAS_WITNESSES */
    uint16_t transition_proof[TL_MAX_EDGES];
    uint16_t timeout_proof[TL_MAX_NODES];
    uint16_t rupture_proof[TL_MAX_NODES];
    /* Optional exported occupancy envelope for multi-arm commitment refinement */
    tl_occupancy_commitment exported_occupancy;
} tl_certificate;

/* Polytope & Farkas verification helpers (pure integer arithmetic, zero float) */
int tl_point_in_polytope(const tl_phys_state *st, const tl_polytope *poly);
int tl_bounds_in_polytope(const tl_state_bounds *bounds, const tl_polytope *poly);
int tl_polytope_subset_direct(const tl_polytope *a, const tl_polytope *b);
int tl_verify_farkas_witness(const tl_polytope *a,
                             const tl_polytope *b,
                             const tl_farkas_witness *w);
int tl_verify_transition_proof(uint16_t from_prim,
                               uint16_t to_prim,
                               uint8_t kind, /* 0=WINDOW, 1=TIMEOUT, 2=RUPTURE */
                               uint16_t proof_id);

/* Multi-arm occupancy refinement & mutual exclusion helpers */
int tl_occ_box_subset(const tl_occ_box *inner, const tl_occ_box *outer);
int tl_occ_box_disjoint(const tl_occ_box *a, const tl_occ_box *b);
int tl_occupancy_refines(const tl_occupancy_commitment *candidate,
                         const tl_occupancy_commitment *committed);
int tl_occupancy_disjoint(const tl_occupancy_commitment *a,
                          const tl_occupancy_commitment *b);

/* Compute the conservative omission-closed occupancy envelope of a primitive */
const tl_primitive_contract *tl_get_primitive(uint16_t prim_id);

#ifdef __cplusplus
}
#endif

#endif /* TL_CERTIFICATE_H */
