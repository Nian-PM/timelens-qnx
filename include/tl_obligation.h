#ifndef TL_OBLIGATION_H
#define TL_OBLIGATION_H

/* TimeLens Omega — Evidence Provenance Guard, Three-Valued Logic & Joint Admission ABI.
 *
 * Embeds TimeLens v1's verified 64-byte `tl_token` (include/timelens.h) directly
 * inside `tl_evidence` so stale caches, calibration/session/clock mismatches,
 * wrong generations, untrusted origins, and payload tampering strictly evaluate
 * to TL_TRUTH_UNKNOWN and NEVER enable any conditional branch.
 */

#include "timelens.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define TL_MAX_PREDICATES 16u

/* Canonical fixture-cell predicate IDs */
enum tl_predicate_id {
    TL_PRED_MODE_ALIGNED       = 0u,
    TL_PRED_MODE_DISPLACED     = 1u,
    TL_PRED_MODE_OBSTRUCTED    = 2u,
    TL_PRED_TACTILE_ALIGNED    = 3u,
    TL_PRED_TACTILE_DISPLACED  = 4u,
    TL_PRED_TACTILE_OBSTRUCTED = 5u,
    TL_PRED_VISION_AVAILABLE   = 6u
};

/* Three-valued Kleene evidence truth domain */
enum tl_truth {
    TL_TRUTH_FALSE   = 0u,
    TL_TRUTH_TRUE    = 1u,
    TL_TRUTH_UNKNOWN = 2u
};

/* Trusted origin classes */
enum tl_origin_flags {
    TL_ORIGIN_UNTRUSTED = 0u,
    TL_ORIGIN_VISION    = 1u << 0,
    TL_ORIGIN_TACTILE   = 1u << 1,
    TL_ORIGIN_LOCAL_ENC = 1u << 2
};

/* Provenance-bound evidence message submitted via tl_observe() */
typedef struct tl_evidence {
    uint64_t generation;            /* Must match currently installed continuation generation */
    uint64_t sequence;              /* Strictly monotonic per-predicate sequence (anti-replay) */
    uint64_t payload_digest;        /* Digest binding observed payload value to this predicate */
    uint64_t integrity_tag;         /* Keyed SipHash-2-4 tag binding header + payload + tl_token */
    uint64_t valid_until_ns;        /* Explicit evidence expiration time (monotonic ns) */
    uint32_t predicate;             /* Predicate index in [0, TL_MAX_PREDICATES) */
    uint32_t provenance_contract;   /* Required origin bitmask / contract ID */
    uint32_t trusted_origin;        /* Declared origin bit (verified against integrity_tag) */
    uint32_t truth_value;           /* TL_TRUTH_FALSE, TL_TRUTH_TRUE, or TL_TRUTH_UNKNOWN */
    tl_token provenance;            /* Embedded v1 64-byte flat-semilattice token */
} tl_evidence;

/* Evidence evaluation diagnostic reasons (0 == valid authenticated TRUE/FALSE) */
enum tl_ev_reason {
    TL_EV_OK              = 0u,
    TL_EV_BAD_PREDICATE   = 1u << 0,
    TL_EV_GEN_MISMATCH    = 1u << 1,
    TL_EV_SEQ_ROLLBACK    = 1u << 2,
    TL_EV_UNTRUSTED_ORIG  = 1u << 3,
    TL_EV_BAD_TRUTH_DOM   = 1u << 4,
    TL_EV_EXPIRED         = 1u << 5,
    TL_EV_INTEGRITY_FAIL  = 1u << 6,
    TL_EV_TOKEN_FAIL      = 1u << 7,
    TL_EV_MISSING         = 1u << 8
};

/* Per-predicate stored state inside the trusted executor */
typedef struct tl_evidence_slot {
    uint8_t  present;
    uint8_t  truth;                 /* TL_TRUTH_FALSE / TRUE / UNKNOWN */
    uint16_t reserved;
    uint32_t last_reason;
    uint32_t token_reasons;
    uint32_t origin_mask;           /* Strictly verified trusted_origin ONLY (never conflated!) */
    uint64_t generation;
    uint64_t sequence;
    uint64_t valid_until_ns;
    uint64_t observed_at_ns;
    uint64_t payload_digest;
    tl_token provenance;            /* Retained for query-time v1 token policy re-evaluation! */
} tl_evidence_slot;

typedef struct tl_evidence_store {
    uint64_t         key0;
    uint64_t         key1;
    tl_policy        token_policy;
    uint32_t         trusted_origin_mask;
    uint32_t         reserved;
    tl_evidence_slot slots[TL_MAX_PREDICATES];
} tl_evidence_store;

/* Joint physical-computational admission ("When Motion Moves Deadlines") */
typedef struct tl_admission_request {
    uint32_t vision_rt_ms;
    uint32_t tactile_rt_ms;
    uint8_t  vision_available;
    uint8_t  tactile_available;
    uint8_t  allow_elastic_prefix;
    uint8_t  allow_tactile_probe;
} tl_admission_request;

typedef struct tl_admission_result {
    uint8_t  admitted;
    uint8_t  used_tactile_probe;
    uint8_t  used_omission_fallback;
    uint8_t  reserved;
    uint16_t selected_prefix_id;
    uint16_t selected_prim_id;
    uint32_t effective_deadline_ms;
    int32_t  slack_ms;
    uint32_t baseline_deadline_ms;
} tl_admission_result;

/* Immutable trusted predicate -> authorized producer origin mapping.
 * Vision owns predicates 0..2; local tactile owns predicates 3..6. */
uint32_t tl_predicate_allowed_origin(uint32_t predicate);

/* SipHash-2-4 keyed binding tag computation (pure zero-alloc C11).
 * `tl_evidence_compute_tag` derives a one-way SipHash-2-4 PRF origin subkey
 * from root (key0, key1). `tl_evidence_compute_tag_subkey` signs with a
 * pre-derived origin subkey directly. */
uint64_t tl_evidence_compute_tag(const tl_evidence *ev, uint64_t key0, uint64_t key1);
uint64_t tl_evidence_compute_tag_subkey(const tl_evidence *ev, uint64_t subkey0, uint64_t subkey1);

/* Initialize evidence store for a fresh generation */
void tl_evidence_store_init(tl_evidence_store *store,
                            const tl_policy *policy,
                            uint32_t trusted_origin_mask,
                            uint64_t key0,
                            uint64_t key1);

/* Reset predicate slots when installing a new continuation generation */
void tl_evidence_store_reset_gen(tl_evidence_store *store);

/* Validate and ingest provenance-bound evidence; returns TL_EV_OK or reason mask.
 * Any failure refuses to store TRUE/FALSE and marks reason without overwriting valid state
 * (or stores UNKNOWN if unpopulated). */
uint32_t tl_evidence_ingest(tl_evidence_store *store,
                            const tl_evidence *ev,
                            uint64_t active_generation,
                            uint64_t now_ns,
                            uint32_t *out_token_reasons);

/* Query three-valued truth at `now_ns` under `required_contract_mask`.
 * Missing, expired, generation-mismatched, or contract-mismatched evidence
 * strictly returns TL_TRUTH_UNKNOWN. */
uint8_t tl_evidence_query(const tl_evidence_store *store,
                          uint32_t predicate,
                          uint64_t active_generation,
                          uint32_t required_contract_mask,
                          uint64_t now_ns);

/* Solve joint physical-computational admission in statically bounded arithmetic */
tl_admission_result tl_joint_admit(const tl_admission_request *req);

#ifdef __cplusplus
}
#endif

#endif /* TL_OBLIGATION_H */
