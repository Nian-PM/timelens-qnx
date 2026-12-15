#ifndef TL_CONTINUATION_H
#define TL_CONTINUATION_H

/* TimeLens Omega — Proof-Carrying Physical Continuation Kernel ABI.
 *
 * Central Object:  Bounded conditional feedback policy DAG (`tl_continuation`)
 *                  paired with a machine-checkable `tl_certificate`.
 * Core Invariant:  Omission Closure — removing ALL optional upstream
 *                  dependencies at ANY reachable node still preserves hard
 *                  physical obligations and terminates in a certified invariant
 *                  resting/holding mode.
 * Three Ops:       tl_install() / tl_observe() / tl_inspect()
 */

#include "tl_certificate.h"
#include "tl_obligation.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct tl_node {
    uint16_t primitive;             /* ID in [0, TL_PRIM_COUNT) */
    uint16_t parameters;            /* Contract / parameter profile ID */
    uint16_t duration_ticks;        /* Local execution horizon before timeout_next */
    uint16_t first_edge;            /* Index into edges[] */
    uint16_t edge_count;            /* Number of outgoing conditional edges (<= TL_MAX_OUT_EDGES) */
    uint16_t timeout_next;          /* Omission-safe successor node index */
    uint16_t rupture_next;          /* Guarded-zone G -> I_recovery successor node index */
    uint8_t  is_invariant_terminal; /* 1 iff certified self-invariant terminal node */
    uint8_t  reserved;
} tl_node;

typedef struct tl_edge {
    uint16_t predicate;             /* Index in [0, TL_MAX_PREDICATES) */
    uint16_t target;                /* Successor node index in [0, node_count) */
    uint32_t evidence_contract;     /* Required origin/contract bitmask */
    uint16_t earliest_tick;         /* Earliest tick edge may fire */
    uint16_t latest_tick;           /* Latest tick edge may fire (<= node.duration_ticks) */
    uint8_t  precedence;            /* Lower precedence value evaluated first */
    uint8_t  required_truth;        /* Must be TL_TRUTH_TRUE or TL_TRUTH_FALSE (NEVER UNKNOWN) */
    uint16_t reserved;
} tl_edge;

typedef struct tl_continuation {
    uint16_t node_count;
    uint16_t edge_count;
    uint16_t root_node;
    uint16_t obligation_set_id;
    tl_node  nodes[TL_MAX_NODES];
    tl_edge  edges[TL_MAX_EDGES];
} tl_continuation;

/* Structured rejection reason bitmask covering all 10 mandatory install checks */
enum tl_verify_reason {
    TL_V_OK                   = 0u,
    TL_V_NULL_ARG             = 1u << 0,
    TL_V_VERSION_MISMATCH     = 1u << 1,
    TL_V_STRUCT_BOUNDS        = 1u << 2,  /* Check 1: capacity/index/edge-range/truth-domain */
    TL_V_NOT_DAG              = 1u << 3,  /* Check 1: non-terminal cycle detected */
    TL_V_BAD_PRIMITIVE        = 1u << 4,  /* Check 2: unknown primitive or bad terminal flag */
    TL_V_ENTRY_PRECHECK       = 1u << 5,  /* Check 3a: current state outside entry contract */
    TL_V_ENTRY_FINAL_RECHECK  = 1u << 6,  /* Check 3b: state moved outside entry before atomic swap */
    TL_V_CONTINUOUS_SAFETY    = 1u << 7,  /* Check 4: primitive tube violates S_safe */
    TL_V_TRANSITION_PROOF     = 1u << 8,  /* Check 5: conditional edge proof / Farkas check failed */
    TL_V_OMISSION_CLOSURE     = 1u << 9,  /* Check 6: timeout path fails to reach invariant terminal */
    TL_V_TIMEOUT_PROOF        = 1u << 10, /* Check 6: timeout transition polytope proof failed */
    TL_V_RUPTURE_CLOSURE      = 1u << 11, /* Check 7: guarded rupture path or proof failed */
    TL_V_RESOURCE_CLOSURE     = 1u << 12, /* Check 8: WCET or local sensor budget exceeded */
    TL_V_COMMITMENT_REFINE    = 1u << 13, /* Check 9: O_new(t) not subset of O_old(t) */
    TL_V_EXPECTED_GEN         = 1u << 14, /* Check 10: CAS expected_gen mismatch */
    TL_V_OCCUPANCY_SOUNDNESS  = 1u << 15  /* Check 9: exported occupancy does not cover reachable nodes */
};

/* Nested physical assurance modes (N subset G subset R) */
enum tl_assurance_mode {
    TL_ASSURANCE_NOMINAL   = 0u,
    TL_ASSURANCE_DEGRADED  = 1u,
    TL_ASSURANCE_UNASSURED = 2u
};

/* Executor fault / event flags */
enum tl_fault_flags {
    TL_FAULT_NONE                 = 0u,
    TL_FAULT_RUPTURE_TRIGGERED    = 1u << 0,
    TL_FAULT_ENTERED_UNASSURED    = 1u << 1,
    TL_FAULT_TIMEOUT_FALLBACK     = 1u << 2,
    TL_FAULT_BAD_EVIDENCE_IGNORED = 1u << 3,
    TL_FAULT_INSTALL_REJECTED     = 1u << 4
};

/* Inspection snapshot returned by tl_inspect() */
typedef struct tl_status {
    uint64_t generation;
    uint64_t snapshot_time_ns;
    uint64_t next_commit_ns;
    uint64_t local_autonomy_ns;
    uint32_t unresolved_predicates;
    uint32_t fault_flags;
    uint16_t obligation_set_id;
    uint16_t active_node;
    uint16_t active_primitive;
    uint16_t node_tick;
    uint8_t  assurance_mode;        /* tl_assurance_mode */
    uint8_t  in_invariant_terminal;
    uint8_t  has_active_plan;
    uint8_t  reserved;
} tl_status;

/* Executor step output (trusted local actuator command) */
typedef struct tl_exec_output {
    int64_t  cmd_z_um;
    int64_t  cmd_vz_um_s;
    int64_t  cmd_y_um;
    int64_t  max_fz_mN;
    uint16_t active_node;
    uint16_t active_primitive;
    uint16_t prev_node;
    uint8_t  assurance_mode;
    uint8_t  transition_kind;       /* 0=STAY, 1=EDGE, 2=TIMEOUT, 3=RUPTURE, 4=UNASSURED */
    uint32_t edge_predicate;        /* Predicate ID if transition_kind == 1 */
    uint32_t fault_flags;
} tl_exec_output;

/* Complete zero-allocation trusted continuation executor state */
typedef struct tl_executor {
    uint64_t                generation;
    uint8_t                 has_active;
    uint8_t                 assurance_mode;
    uint16_t                active_node;
    uint16_t                node_tick;
    uint16_t                reserved;
    uint32_t                fault_flags;
    uint32_t                rejected_installs;
    uint32_t                accepted_installs;
    uint32_t                rejected_evidence;
    uint64_t                last_tick_ns;
    tl_continuation         active_plan;
    tl_certificate          active_cert;
    tl_occupancy_commitment active_commitment;
    tl_resource_budget      budget;
    tl_evidence_store       evidence;
    tl_state_bounds         current_bounds;
    tl_phys_state           current_state;
} tl_executor;

/* Statically bounded verification of all offline/online obligations (Checks 1..9) */
uint32_t tl_verify_proposal(const tl_continuation *prop,
                            const tl_certificate *cert,
                            const tl_state_bounds *entry_bounds,
                            const tl_resource_budget *budget,
                            const tl_occupancy_commitment *active_commitment,
                            uint16_t *out_reachable_mask);

/* Compute remaining omission-closed local autonomy horizon in ticks from a node */
uint32_t tl_compute_local_autonomy_ticks(const tl_continuation *plan,
                                         uint16_t start_node,
                                         uint16_t elapsed_in_node);

/* Executor lifecycle & three canonical operations: tl_install / tl_observe / tl_inspect */
void tl_executor_init(tl_executor *exec,
                      const tl_resource_budget *budget,
                      const tl_policy *token_policy,
                      uint32_t trusted_origin_mask,
                      uint64_t key0,
                      uint64_t key1);

/* Install an initial bootstrap invariant safe-hold (generation 1) */
uint32_t tl_executor_bootstrap_safe_hold(tl_executor *exec,
                                         const tl_phys_state *initial_state,
                                         uint64_t now_ns);

/* Update current conservative physical state bounds from trusted local sensors */
void tl_executor_update_state(tl_executor *exec,
                              const tl_phys_state *state,
                              const tl_state_bounds *bounds);

/* Operation 1: Atomic transactional installation with pre-check + final entry recheck.
 * `recheck_bounds` may differ from `precheck_bounds` to model state evolution during
 * verification; pass NULL to reuse `exec->current_bounds`.
 * On ANY failure, returns non-zero reason mask and leaves active plan/gen untouched! */
uint32_t tl_install(tl_executor *exec,
                    const tl_continuation *proposal,
                    const tl_certificate *cert,
                    uint64_t expected_gen,
                    const tl_state_bounds *final_recheck_bounds,
                    uint64_t now_ns,
                    uint64_t *out_installed_gen);

/* Operation 2: Submit provenance-bound evidence (3-valued Kleene logic) */
uint32_t tl_observe(tl_executor *exec,
                    const tl_evidence *ev,
                    uint64_t now_ns,
                    uint32_t *out_token_reasons);

/* Operation 3: Non-blocking deterministic inspection of continuation status */
void tl_inspect(const tl_executor *exec, uint64_t now_ns, tl_status *out_status);

/* Deterministic local execution step (runs purely locally, zero upstream dependencies) */
tl_exec_output tl_execute_tick(tl_executor *exec,
                               const tl_phys_state *measured_state,
                               uint64_t now_ns);

/* Helper: derive conservative occupancy commitment covering all reachable nodes of plan */
void tl_compute_plan_occupancy(const tl_continuation *plan,
                               uint32_t commitment_id,
                               tl_occupancy_commitment *out_occ);

#ifdef __cplusplus
}
#endif

#endif /* TL_CONTINUATION_H */
