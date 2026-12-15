/* TimeLens Omega — Statically Bounded Proof-Carrying Continuation Verifier.
 *
 * Enforces Obligations 1..9 of transactional `tl_install()` in strictly bounded
 * worst-case time (zero dynamic allocation, fixed TL_MAX_NODES=16, TL_MAX_EDGES=48).
 *
 * Operation bound:
 *   T_verify <= N_max * c_n + E_max * c_e + N_max^2 * c_reach + B_occ * c_occ + c_0
 */

#include "tl_continuation.h"
#include <string.h>

static uint32_t verify_node_safety(uint16_t prim_id) {
    const tl_primitive_contract *p = tl_get_primitive(prim_id);
    if (!p) {
        return TL_V_BAD_PRIMITIVE;
    }
    if (!tl_polytope_subset_direct(&p->entry, &p->nominal) ||
        !tl_polytope_subset_direct(&p->nominal, &p->guarded) ||
        !tl_polytope_subset_direct(&p->guarded, &TL_SAFE_POLYTOPE) ||
        !tl_polytope_subset_direct(&p->exit_window, &TL_SAFE_POLYTOPE) ||
        !tl_polytope_subset_direct(&p->exit_timeout, &TL_SAFE_POLYTOPE) ||
        !tl_polytope_subset_direct(&p->exit_rupture, &TL_SAFE_POLYTOPE)) {
        return TL_V_CONTINUOUS_SAFETY;
    }
    return TL_V_OK;
}

static void box_union(tl_occ_box *acc, const tl_occ_box *b) {
    if (b->x_lo_um < acc->x_lo_um) acc->x_lo_um = b->x_lo_um;
    if (b->x_hi_um > acc->x_hi_um) acc->x_hi_um = b->x_hi_um;
    if (b->z_lo_um < acc->z_lo_um) acc->z_lo_um = b->z_lo_um;
    if (b->z_hi_um > acc->z_hi_um) acc->z_hi_um = b->z_hi_um;
}

void tl_compute_plan_occupancy(const tl_continuation *plan,
                               uint32_t commitment_id,
                               tl_occupancy_commitment *out_occ) {
    if (!out_occ) {
        return;
    }
    memset(out_occ, 0, sizeof(*out_occ));
    if (!plan || plan->node_count == 0u || plan->node_count > TL_MAX_NODES ||
        plan->edge_count > TL_MAX_EDGES ||
        plan->root_node >= plan->node_count) {
        return;
    }

    /* Compute reachable node mask including conditional, timeout, and rupture targets */
    uint16_t reach = (uint16_t)(1u << plan->root_node);
    for (uint32_t iter = 0; iter < plan->node_count; ++iter) {
        uint16_t next_reach = reach;
        for (uint16_t u = 0; u < plan->node_count; ++u) {
            if (!(reach & (uint16_t)(1u << u))) continue;
            const tl_node *nd = &plan->nodes[u];
            if (nd->timeout_next < plan->node_count) {
                next_reach |= (uint16_t)(1u << nd->timeout_next);
            }
            if (nd->rupture_next < plan->node_count) {
                next_reach |= (uint16_t)(1u << nd->rupture_next);
            }
            uint32_t end_e = (uint32_t)nd->first_edge + (uint32_t)nd->edge_count;
            if (end_e <= plan->edge_count) {
                for (uint32_t e = nd->first_edge; e < end_e; ++e) {
                    if (plan->edges[e].target < plan->node_count) {
                        next_reach |= (uint16_t)(1u << plan->edges[e].target);
                    }
                }
            }
        }
        reach = next_reach;
    }

    int have_any = 0;
    int have_non_term = 0;
    tl_occ_box all_union = { 0, 0, 0, 0 };

    for (uint16_t u = 0; u < plan->node_count; ++u) {
        if (!(reach & (uint16_t)(1u << u))) continue;
        const tl_primitive_contract *p = tl_get_primitive(plan->nodes[u].primitive);
        if (!p) continue;
        if (!have_any) {
            all_union = p->occupancy;
            have_any = 1;
        } else {
            box_union(&all_union, &p->occupancy);
        }
        if (!plan->nodes[u].is_invariant_terminal) {
            have_non_term = 1;
        }
    }

    if (!have_any) {
        return;
    }
    (void)have_non_term;

    /* P0-4 Soundness: Conservatively retain the full reachable occupancy union
     * in terminal_box as well so containment holds for ALL t >= 0, even when a
     * multi-stage plan or late rupture remains transient beyond the 1,600 ms
     * bucket horizon (32 x 50 ms). */
    out_occ->commitment_id = commitment_id;
    out_occ->active = 1u;
    for (uint32_t b = 0; b < TL_OCC_BUCKETS; ++b) {
        out_occ->buckets[b] = all_union;
    }
    out_occ->terminal_box = all_union;
}

uint32_t tl_compute_local_autonomy_ticks(const tl_continuation *plan,
                                         uint16_t start_node,
                                         uint16_t elapsed_in_node) {
    if (!plan || plan->node_count == 0u || plan->node_count > TL_MAX_NODES ||
        start_node >= plan->node_count) {
        return 0u;
    }

    /* Follow the omission-closed timeout spine until reaching an invariant terminal.
     * Invariant terminals hold indefinitely; we report remaining transient ticks plus
     * the terminal holding horizon so callers see >= 1,000 ms certified autonomy. */
    uint32_t total_ticks = 0u;
    uint16_t cur = start_node;
    uint16_t visited = 0u;

    for (uint32_t step = 0; step < TL_MAX_NODES; ++step) {
        if (cur >= plan->node_count) {
            return 0u;
        }
        const tl_node *nd = &plan->nodes[cur];
        uint32_t rem = nd->duration_ticks;
        if (step == 0u) {
            rem = (elapsed_in_node < nd->duration_ticks)
                  ? (uint32_t)(nd->duration_ticks - elapsed_in_node)
                  : 0u;
        }
        total_ticks += rem;
        if (nd->is_invariant_terminal) {
            return total_ticks;
        }
        if (visited & (uint16_t)(1u << cur)) {
            return 0u; /* Cycle: not omission-closed */
        }
        visited |= (uint16_t)(1u << cur);
        cur = nd->timeout_next;
    }
    return 0u;
}

uint32_t tl_verify_proposal(const tl_continuation *prop,
                            const tl_certificate *cert,
                            const tl_state_bounds *entry_bounds,
                            const tl_resource_budget *budget,
                            const tl_occupancy_commitment *active_commitment,
                            uint16_t *out_reachable_mask) {
    if (out_reachable_mask) {
        *out_reachable_mask = 0u;
    }
    if (!prop || !cert || !entry_bounds || !budget) {
        return TL_V_NULL_ARG;
    }

    uint32_t reasons = TL_V_OK;

    /* Check 2a: Versioned certified library & physics model match */
    if (cert->library_version != TL_OMEGA_LIBRARY_VERSION ||
        cert->model_version != TL_OMEGA_MODEL_VERSION) {
        reasons |= TL_V_VERSION_MISMATCH;
    }

    /* Check 1a: Structural capacity & index bounds */
    if (prop->node_count == 0u || prop->node_count > TL_MAX_NODES ||
        prop->edge_count > TL_MAX_EDGES ||
        prop->root_node >= prop->node_count) {
        return reasons | TL_V_STRUCT_BOUNDS;
    }

    for (uint16_t u = 0; u < prop->node_count; ++u) {
        const tl_node *nd = &prop->nodes[u];
        if (nd->edge_count > TL_MAX_OUT_EDGES ||
            (uint32_t)nd->first_edge + (uint32_t)nd->edge_count > prop->edge_count ||
            nd->timeout_next >= prop->node_count ||
            nd->rupture_next >= prop->node_count ||
            nd->duration_ticks == 0u) {
            reasons |= TL_V_STRUCT_BOUNDS;
        }
        /* Check 2b: Approved versioned primitive contract + terminal flag consistency */
        const tl_primitive_contract *pc = tl_get_primitive(nd->primitive);
        if (!pc || nd->parameters != 0u) {
            reasons |= TL_V_BAD_PRIMITIVE;
        } else {
            if ((nd->is_invariant_terminal ? 1u : 0u) != (pc->is_invariant_terminal ? 1u : 0u)) {
                reasons |= TL_V_BAD_PRIMITIVE;
            }
            /* P0 #2: Bind node duration_ticks strictly to certified primitive contract bounds */
            if (nd->duration_ticks < pc->min_duration_ticks ||
                nd->duration_ticks > pc->max_duration_ticks) {
                reasons |= TL_V_STRUCT_BOUNDS;
            }
            if (nd->is_invariant_terminal && nd->timeout_next != u) {
                reasons |= TL_V_OMISSION_CLOSURE;
            }
            /* Check 4: Continuous tube & exit safety subset of S_safe */
            reasons |= verify_node_safety(nd->primitive);
        }

        /* Validate outgoing conditional edges */
        if ((uint32_t)nd->first_edge + (uint32_t)nd->edge_count <= prop->edge_count) {
            for (uint32_t e = nd->first_edge; e < (uint32_t)nd->first_edge + nd->edge_count; ++e) {
                const tl_edge *ed = &prop->edges[e];
                if (ed->target >= prop->node_count ||
                    ed->predicate >= TL_MAX_PREDICATES ||
                    ed->earliest_tick > ed->latest_tick ||
                    ed->latest_tick > nd->duration_ticks ||
                    (ed->required_truth != TL_TRUTH_FALSE && ed->required_truth != TL_TRUTH_TRUE)) {
                    reasons |= TL_V_STRUCT_BOUNDS;
                }
                if (nd->is_invariant_terminal) {
                    /* Terminals must not depend on conditional exits to stay invariant */
                    reasons |= TL_V_STRUCT_BOUNDS;
                }
            }
        }
    }

    if (reasons & (TL_V_STRUCT_BOUNDS | TL_V_BAD_PRIMITIVE)) {
        return reasons;
    }

    /* Check 1b: Strict DAG acyclicity over normal execution graph
     * (conditional edges U {u -> timeout_next | !is_invariant_terminal(u)}).
     * Uses Kahn's iterative topological peeling in O(N^2) bounded steps (N <= 16). */
    uint8_t indeg[TL_MAX_NODES];
    memset(indeg, 0, sizeof(indeg));
    for (uint16_t u = 0; u < prop->node_count; ++u) {
        const tl_node *nd = &prop->nodes[u];
        if (!nd->is_invariant_terminal) {
            indeg[nd->timeout_next]++;
        }
        for (uint32_t e = nd->first_edge; e < (uint32_t)nd->first_edge + nd->edge_count; ++e) {
            indeg[prop->edges[e].target]++;
        }
    }
    uint16_t peeled = 0u;
    uint16_t peeled_mask = 0u;
    for (uint16_t pass = 0; pass < prop->node_count; ++pass) {
        int found = 0;
        for (uint16_t u = 0; u < prop->node_count; ++u) {
            if ((peeled_mask & (uint16_t)(1u << u)) == 0u && indeg[u] == 0u) {
                peeled_mask |= (uint16_t)(1u << u);
                peeled++;
                found = 1;
                const tl_node *nd = &prop->nodes[u];
                if (!nd->is_invariant_terminal && indeg[nd->timeout_next] > 0u) {
                    indeg[nd->timeout_next]--;
                }
                for (uint32_t e = nd->first_edge; e < (uint32_t)nd->first_edge + nd->edge_count; ++e) {
                    uint16_t t = prop->edges[e].target;
                    if (indeg[t] > 0u) indeg[t]--;
                }
            }
        }
        if (!found) break;
    }
    if (peeled != prop->node_count) {
        reasons |= TL_V_NOT_DAG;
    }

    /* Compute reachable node sets:
     *  - normal_reach: reachable via conditional edges + timeout_next from root_node
     *  - full_reach:   also includes rupture_next recovery nodes */
    uint16_t normal_reach = (uint16_t)(1u << prop->root_node);
    for (uint16_t iter = 0; iter < prop->node_count; ++iter) {
        uint16_t next_m = normal_reach;
        for (uint16_t u = 0; u < prop->node_count; ++u) {
            if (!(normal_reach & (uint16_t)(1u << u))) continue;
            const tl_node *nd = &prop->nodes[u];
            next_m |= (uint16_t)(1u << nd->timeout_next);
            for (uint32_t e = nd->first_edge; e < (uint32_t)nd->first_edge + nd->edge_count; ++e) {
                next_m |= (uint16_t)(1u << prop->edges[e].target);
            }
        }
        normal_reach = next_m;
    }

    uint16_t full_reach = normal_reach;
    for (uint16_t iter = 0; iter < prop->node_count; ++iter) {
        uint16_t next_m = full_reach;
        for (uint16_t u = 0; u < prop->node_count; ++u) {
            if (!(full_reach & (uint16_t)(1u << u))) continue;
            const tl_node *nd = &prop->nodes[u];
            next_m |= (uint16_t)(1u << nd->timeout_next);
            next_m |= (uint16_t)(1u << nd->rupture_next);
            for (uint32_t e = nd->first_edge; e < (uint32_t)nd->first_edge + nd->edge_count; ++e) {
                next_m |= (uint16_t)(1u << prop->edges[e].target);
            }
        }
        full_reach = next_m;
    }
    if (out_reachable_mask) {
        *out_reachable_mask = full_reach;
    }

    /* Check 3a: Entry pre-check against conservative current physical state bounds
     * AND P0 #1: root node must NEVER start directly in an uncleared insertion primitive! */
    const tl_node *root_nd = &prop->nodes[prop->root_node];
    const tl_primitive_contract *root_pc = tl_get_primitive(root_nd->primitive);
    if (cert->entry_contract_prim != root_nd->primitive ||
        !tl_bounds_in_polytope(entry_bounds, &root_pc->entry)) {
        reasons |= TL_V_ENTRY_PRECHECK;
    }
    if (root_pc->requires_clearance) {
        reasons |= TL_V_OMISSION_CLOSURE;
    }

    /* Check 6a: Precompute omission-closure status for EVERY node:
     * timeout-only chain (all optional edges erased) reaches a certified invariant terminal
     * AND every timeout hop passes its polytope/Farkas transition proof! */
    uint8_t omission_ok[TL_MAX_NODES];
    memset(omission_ok, 0, sizeof(omission_ok));
    for (uint16_t u = 0; u < prop->node_count; ++u) {
        uint16_t cur = u;
        uint16_t seen = 0u;
        int ok = 0;
        for (uint16_t step = 0; step <= prop->node_count; ++step) {
            const tl_node *cn = &prop->nodes[cur];
            if (cn->is_invariant_terminal) {
                if (cn->timeout_next == cur &&
                    tl_verify_transition_proof(cn->primitive, cn->primitive, 1u, cert->timeout_proof[cur])) {
                    ok = 1;
                }
                break;
            }
            if (seen & (uint16_t)(1u << cur)) {
                break; /* Cycle along timeout spine */
            }
            seen |= (uint16_t)(1u << cur);
            uint16_t nxt = cn->timeout_next;
            const tl_primitive_contract *from_pc = tl_get_primitive(cn->primitive);
            const tl_primitive_contract *to_pc = tl_get_primitive(prop->nodes[nxt].primitive);
            /* P0 #1: Timeout spine MUST NEVER enter a clearance-requiring primitive
             * from an uncleared primitive (prevents insertion without clearance on silence!) */
            if (!from_pc->requires_clearance && to_pc->requires_clearance) {
                reasons |= TL_V_OMISSION_CLOSURE;
                break;
            }
            if (!tl_verify_transition_proof(cn->primitive, prop->nodes[nxt].primitive, 1u, cert->timeout_proof[cur])) {
                reasons |= TL_V_TIMEOUT_PROOF;
                break;
            }
            cur = nxt;
        }
        omission_ok[u] = (uint8_t)ok;
    }

    /* Verify Checks 5, 6b, 7, 8 across EVERY reachable node (normal + rupture recovery) */
    for (uint16_t u = 0; u < prop->node_count; ++u) {
        if (!(full_reach & (uint16_t)(1u << u))) continue;
        const tl_node *nd = &prop->nodes[u];
        const tl_primitive_contract *pc = tl_get_primitive(nd->primitive);

        /* Check 6b: Omission closure MUST hold at EVERY reachable node!
         * Also enforce cert->terminal_contract_mask covers every reachable terminal. */
        if (!omission_ok[u]) {
            reasons |= TL_V_OMISSION_CLOSURE;
        }
        if (nd->is_invariant_terminal &&
            (cert->terminal_contract_mask & (uint16_t)(1u << nd->primitive)) == 0u) {
            reasons |= TL_V_BAD_PRIMITIVE;
        }

        /* Check 5: Transition closure (conditional edge exit-at-window subset target entry),
         * immutable predicate-to-origin authority (P0-3), AND positive clearance discipline. */
        for (uint32_t e = nd->first_edge; e < (uint32_t)nd->first_edge + nd->edge_count; ++e) {
            const tl_edge *ed = &prop->edges[e];
            uint16_t target_prim = prop->nodes[ed->target].primitive;
            const tl_primitive_contract *tpc = tl_get_primitive(target_prim);
            uint32_t allowed_orig = tl_predicate_allowed_origin(ed->predicate);
            if (allowed_orig == TL_ORIGIN_UNTRUSTED || ed->evidence_contract != allowed_orig) {
                reasons |= TL_V_OMISSION_CLOSURE;
            }
            if (!tl_verify_transition_proof(nd->primitive, target_prim, 0u, cert->transition_proof[e])) {
                reasons |= TL_V_TRANSITION_PROOF;
            }
            if (tpc && tpc->requires_clearance) {
                int valid_clr_pred =
                    (ed->required_truth == TL_TRUTH_TRUE) &&
                    ((target_prim == TL_PRIM_INSERT_CENTER &&
                      (ed->predicate == TL_PRED_MODE_ALIGNED || ed->predicate == TL_PRED_TACTILE_ALIGNED)) ||
                     ((target_prim == TL_PRIM_ALIGN_SHIFT || target_prim == TL_PRIM_INSERT_SHIFTED) &&
                      (ed->predicate == TL_PRED_MODE_DISPLACED || ed->predicate == TL_PRED_TACTILE_DISPLACED)));
                if (!valid_clr_pred) {
                    reasons |= TL_V_OMISSION_CLOSURE;
                }
            }
        }

        /* Check 7: Nested rupture closure (non-terminal node G -> I_recovery via rupture_next) */
        if (!nd->is_invariant_terminal) {
            uint16_t rn = nd->rupture_next;
            uint16_t rn_prim = prop->nodes[rn].primitive;
            if (rn == u ||
                !omission_ok[rn] ||
                !tl_verify_transition_proof(nd->primitive, rn_prim, 2u, cert->rupture_proof[u])) {
                reasons |= TL_V_RUPTURE_CLOSURE;
            }
        }

        /* Check 8: Resource closure (reserved local WCET & local sensors) */
        if (pc->wcet_us > budget->max_tick_wcet_us ||
            (pc->local_sensor_mask & budget->available_local_sensor_mask) != pc->local_sensor_mask) {
            reasons |= TL_V_RESOURCE_CLOSURE;
        }
    }

    /* Check 8b: Minimum local autonomy horizon */
    if (budget->min_autonomy_ticks > 0u) {
        uint32_t h_ticks = tl_compute_local_autonomy_ticks(prop, prop->root_node, 0u);
        if (h_ticks < budget->min_autonomy_ticks) {
            reasons |= TL_V_RESOURCE_CLOSURE;
        }
    }

    /* Check 9: P1 #7 — ALWAYS verify occupancy soundness whenever cert exports an active
     * occupancy commitment (even on initial install without prior commitment!).
     * When active_commitment is active, additionally enforce monotonic refinement O_new <= O_old. */
    if (cert->exported_occupancy.active) {
        tl_occupancy_commitment required_occ;
        tl_compute_plan_occupancy(prop, cert->occupancy_commitment_id, &required_occ);
        if (!tl_occupancy_refines(&required_occ, &cert->exported_occupancy)) {
            reasons |= TL_V_OCCUPANCY_SOUNDNESS;
        }
    }
    if (active_commitment && active_commitment->active) {
        if (!cert->exported_occupancy.active) {
            reasons |= TL_V_COMMITMENT_REFINE;
        } else if (!tl_occupancy_refines(&cert->exported_occupancy, active_commitment)) {
            reasons |= TL_V_COMMITMENT_REFINE;
        }
    }

    return reasons;
}
