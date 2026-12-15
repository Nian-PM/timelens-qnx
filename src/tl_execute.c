/* TimeLens Omega — Atomic Transactional Installer & Deterministic Local Executor.
 *
 * Implements the three canonical TimeLens Omega operations:
 *   - tl_install() : Atomic transactional installation with pre-check + final entry recheck
 *                    and zero-loss rejection (leaves active continuation untouched on failure).
 *   - tl_observe() : Provenance-bound three-valued evidence ingestion.
 *   - tl_inspect() : Non-blocking deterministic status & commit-horizon snapshot.
 * Plus `tl_execute_tick()`: pure local hard-RT execution with nested contracts
 * (NOMINAL -> DEGRADED rupture recovery -> honest UNASSURED emergency reflex).
 */

#include "tl_continuation.h"
#include <string.h>

void tl_executor_init(tl_executor *exec,
                      const tl_resource_budget *budget,
                      const tl_policy *token_policy,
                      uint32_t trusted_origin_mask,
                      uint64_t key0,
                      uint64_t key1) {
    if (!exec) {
        return;
    }
    memset(exec, 0, sizeof(*exec));
    if (budget) {
        exec->budget = *budget;
    } else {
        exec->budget.max_tick_wcet_us = 100u;
        exec->budget.available_local_sensor_mask = 0x7u;
        exec->budget.min_autonomy_ticks = 0u;
    }
    tl_evidence_store_init(&exec->evidence, token_policy, trusted_origin_mask, key0, key1);
    exec->assurance_mode = (uint8_t)TL_ASSURANCE_UNASSURED;
}

void tl_executor_update_state(tl_executor *exec,
                              const tl_phys_state *state,
                              const tl_state_bounds *bounds) {
    if (!exec) {
        return;
    }
    if (state) {
        exec->current_state = *state;
    }
    if (bounds) {
        exec->current_bounds = *bounds;
    } else if (state) {
        for (uint32_t i = 0; i < TL_POLY_DIM; ++i) {
            exec->current_bounds.lo[i] = state->x[i];
            exec->current_bounds.hi[i] = state->x[i];
        }
    }
}

uint32_t tl_executor_bootstrap_safe_hold(tl_executor *exec,
                                         const tl_phys_state *initial_state,
                                         uint64_t now_ns) {
    if (!exec || !initial_state) {
        return TL_V_NULL_ARG;
    }
    tl_executor_update_state(exec, initial_state, NULL);

    tl_continuation hold_plan;
    tl_certificate hold_cert;
    memset(&hold_plan, 0, sizeof(hold_plan));
    memset(&hold_cert, 0, sizeof(hold_cert));

    hold_plan.node_count = 1u;
    hold_plan.edge_count = 0u;
    hold_plan.root_node = 0u;
    hold_plan.obligation_set_id = 0u;
    hold_plan.nodes[0].primitive = TL_PRIM_SAFE_HOLD;
    hold_plan.nodes[0].duration_ticks = 100u;
    hold_plan.nodes[0].timeout_next = 0u;
    hold_plan.nodes[0].rupture_next = 0u;
    hold_plan.nodes[0].is_invariant_terminal = 1u;

    hold_cert.library_version = TL_OMEGA_LIBRARY_VERSION;
    hold_cert.model_version = TL_OMEGA_MODEL_VERSION;
    hold_cert.entry_contract_prim = TL_PRIM_SAFE_HOLD;
    hold_cert.terminal_contract_mask = (uint16_t)(1u << TL_PRIM_SAFE_HOLD);
    hold_cert.timeout_proof[0] = TL_PROOF_DIRECT_DIAG;
    hold_cert.rupture_proof[0] = TL_PROOF_DIRECT_DIAG;

    uint64_t gen = 0u;
    return tl_install(exec, &hold_plan, &hold_cert, exec->generation, NULL, now_ns, &gen);
}

uint32_t tl_install(tl_executor *exec,
                    const tl_continuation *proposal,
                    const tl_certificate *cert,
                    uint64_t expected_gen,
                    const tl_state_bounds *final_recheck_bounds,
                    uint64_t now_ns,
                    uint64_t *out_installed_gen) {
    if (!exec || !proposal || !cert) {
        return TL_V_NULL_ARG;
    }
    if (out_installed_gen) {
        *out_installed_gen = exec->generation;
    }

    /* Check 10a: Expected generation CAS guard */
    if (expected_gen != exec->generation) {
        exec->rejected_installs++;
        exec->fault_flags |= TL_FAULT_INSTALL_REJECTED;
        return TL_V_EXPECTED_GEN;
    }

    /* Checks 1..9 (including Check 3a pre-check against current_bounds) */
    uint16_t reach_mask = 0u;
    uint32_t reasons = tl_verify_proposal(
        proposal,
        cert,
        &exec->current_bounds,
        &exec->budget,
        &exec->active_commitment,
        &reach_mask
    );
    if (reasons != TL_V_OK) {
        /* Check 10b: Zero-loss rejection — active_plan, generation, node, tick untouched! */
        exec->rejected_installs++;
        exec->fault_flags |= TL_FAULT_INSTALL_REJECTED;
        return reasons;
    }

    /* Check 3b: FINAL ATOMIC ENTRY RECHECK right before activation swap!
     * Protects against state evolution during verification latency. */
    const tl_state_bounds *recheck = final_recheck_bounds ? final_recheck_bounds : &exec->current_bounds;
    const tl_primitive_contract *root_pc = tl_get_primitive(proposal->nodes[proposal->root_node].primitive);
    if (!root_pc || !tl_bounds_in_polytope(recheck, &root_pc->entry)) {
        exec->rejected_installs++;
        exec->fault_flags |= TL_FAULT_INSTALL_REJECTED;
        return TL_V_ENTRY_FINAL_RECHECK;
    }

    /* Atomic transactional activation: commit new continuation & advance generation */
    exec->active_plan = *proposal;
    exec->active_cert = *cert;
    exec->has_active = 1u;
    exec->generation += 1u;
    exec->active_node = proposal->root_node;
    exec->node_tick = 0u;
    exec->assurance_mode = (uint8_t)TL_ASSURANCE_NOMINAL;
    exec->accepted_installs++;
    exec->last_tick_ns = now_ns;
    if (cert->exported_occupancy.active) {
        exec->active_commitment = cert->exported_occupancy;
    }
    tl_evidence_store_reset_gen(&exec->evidence);

    if (out_installed_gen) {
        *out_installed_gen = exec->generation;
    }
    return TL_V_OK;
}

uint32_t tl_observe(tl_executor *exec,
                    const tl_evidence *ev,
                    uint64_t now_ns,
                    uint32_t *out_token_reasons) {
    if (!exec || !ev) {
        if (out_token_reasons) *out_token_reasons = 0u;
        return TL_EV_BAD_PREDICATE;
    }
    uint32_t r = tl_evidence_ingest(&exec->evidence, ev, exec->generation, now_ns, out_token_reasons);
    if (r != TL_EV_OK) {
        exec->rejected_evidence++;
        exec->fault_flags |= TL_FAULT_BAD_EVIDENCE_IGNORED;
    }
    return r;
}

void tl_inspect(const tl_executor *exec, uint64_t now_ns, tl_status *out_status) {
    if (!out_status) {
        return;
    }
    memset(out_status, 0, sizeof(*out_status));
    if (!exec) {
        out_status->assurance_mode = (uint8_t)TL_ASSURANCE_UNASSURED;
        return;
    }

    out_status->generation = exec->generation;
    out_status->snapshot_time_ns = now_ns;
    out_status->fault_flags = exec->fault_flags;
    out_status->assurance_mode = exec->assurance_mode;
    out_status->has_active_plan = exec->has_active;

    if (!exec->has_active || exec->active_node >= exec->active_plan.node_count) {
        return;
    }

    const tl_node *nd = &exec->active_plan.nodes[exec->active_node];
    out_status->obligation_set_id = exec->active_plan.obligation_set_id;
    out_status->active_node = exec->active_node;
    out_status->active_primitive = nd->primitive;
    out_status->node_tick = exec->node_tick;
    out_status->in_invariant_terminal = nd->is_invariant_terminal;

    /* Next commit horizon: latest tick of outgoing conditional edges (or timeout tick) */
    uint32_t commit_tick = nd->duration_ticks;
    uint32_t unresolved = 0u;
    for (uint32_t e = nd->first_edge; e < (uint32_t)nd->first_edge + nd->edge_count; ++e) {
        const tl_edge *ed = &exec->active_plan.edges[e];
        if (ed->latest_tick < commit_tick) {
            commit_tick = ed->latest_tick;
        }
        uint8_t tv = tl_evidence_query(&exec->evidence, ed->predicate, exec->generation,
                                       ed->evidence_contract, now_ns);
        if (tv == TL_TRUTH_UNKNOWN) {
            unresolved |= (1u << ed->predicate);
        }
    }
    out_status->unresolved_predicates = unresolved;

    if (exec->assurance_mode == (uint8_t)TL_ASSURANCE_UNASSURED) {
        /* Once UNASSURED, never advertise remaining certified commit/autonomy horizon. */
        out_status->next_commit_ns = now_ns;
        out_status->local_autonomy_ns = 0u;
    } else {
        uint32_t rem_commit_ticks = (exec->node_tick < commit_tick)
                                    ? (commit_tick - exec->node_tick)
                                    : 0u;
        out_status->next_commit_ns = now_ns + (uint64_t)rem_commit_ticks * TL_TICK_NS;

        uint32_t auto_ticks = tl_compute_local_autonomy_ticks(
            &exec->active_plan, exec->active_node, exec->node_tick
        );
        out_status->local_autonomy_ns = (uint64_t)auto_ticks * TL_TICK_NS;
    }
}

tl_exec_output tl_execute_tick(tl_executor *exec,
                               const tl_phys_state *measured_state,
                               uint64_t now_ns) {
    tl_exec_output out;
    memset(&out, 0, sizeof(out));
    out.assurance_mode = (uint8_t)TL_ASSURANCE_UNASSURED;

    if (!exec || !measured_state || !exec->has_active ||
        exec->active_node >= exec->active_plan.node_count) {
        /* Safe emergency reflex command */
        out.cmd_z_um = 120000;
        out.cmd_vz_um_s = 0;
        out.cmd_y_um = 0;
        out.max_fz_mN = 20000;
        out.transition_kind = 4u;
        return out;
    }

    tl_executor_update_state(exec, measured_state, NULL);
    exec->last_tick_ns = now_ns;

    uint16_t cur_idx = exec->active_node;
    const tl_node *nd = &exec->active_plan.nodes[cur_idx];
    const tl_primitive_contract *pc = tl_get_primitive(nd->primitive);
    out.prev_node = cur_idx;

    /* P0-2B: Latched UNASSURED emergency reflex — once assurance is lost, NEVER
     * resume the prior maneuver (even if a subsequent reading re-enters G) until
     * an explicit new `tl_install()` requalifies the executor! */
    if (exec->assurance_mode == (uint8_t)TL_ASSURANCE_UNASSURED) {
        out.active_node = cur_idx;
        out.active_primitive = nd->primitive;
        out.assurance_mode = (uint8_t)TL_ASSURANCE_UNASSURED;
        out.transition_kind = 4u;
        out.fault_flags = exec->fault_flags;
        out.cmd_z_um = 118000;
        out.cmd_vz_um_s = 0;
        out.cmd_y_um = measured_state->x[2];
        out.max_fz_mN = 15000;
        return out;
    }

    /* Step 1: Evaluate nested physical contracts N subset G subset R */
    int in_nominal = tl_point_in_polytope(measured_state, &pc->nominal);
    int in_guarded = in_nominal ? 1 : tl_point_in_polytope(measured_state, &pc->guarded);

    if (!in_guarded) {
        /* Exited guarded region G -> first-class honest latched UNASSURED state! */
        exec->assurance_mode = (uint8_t)TL_ASSURANCE_UNASSURED;
        exec->fault_flags |= TL_FAULT_ENTERED_UNASSURED;
        out.active_node = cur_idx;
        out.active_primitive = nd->primitive;
        out.assurance_mode = (uint8_t)TL_ASSURANCE_UNASSURED;
        out.transition_kind = 4u; /* UNASSURED emergency reflex */
        out.fault_flags = exec->fault_flags;
        /* Best-effort conservative stop-and-retract reflex */
        out.cmd_z_um = 118000;
        out.cmd_vz_um_s = 0;
        out.cmd_y_um = measured_state->x[2];
        out.max_fz_mN = 15000;
        return out;
    }

    if (!in_nominal) {
        /* P0-2A: An invariant terminal outside its nominal tube N (in G \ N)
         * MUST NOT report NOMINAL; downgrade honestly to DEGRADED while holding! */
        if (nd->is_invariant_terminal) {
            exec->assurance_mode = (uint8_t)TL_ASSURANCE_DEGRADED;
            exec->fault_flags |= TL_FAULT_RUPTURE_TRIGGERED;
        } else {
            /* Inside guarded zone G \ N -> one-shot certified DEGRADED recovery via rupture_next.
             * A second rupture while already DEGRADED honestly escalates to latched UNASSURED
             * (prevents any rupture ping-pong cycle). */
            uint16_t rn = nd->rupture_next;
            const tl_primitive_contract *rpc = tl_get_primitive(exec->active_plan.nodes[rn].primitive);
            if (exec->assurance_mode == (uint8_t)TL_ASSURANCE_NOMINAL &&
                rn != cur_idx && rpc && tl_point_in_polytope(measured_state, &rpc->entry)) {
                exec->active_node = rn;
                exec->node_tick = 0u;
                exec->assurance_mode = (uint8_t)TL_ASSURANCE_DEGRADED;
                exec->fault_flags |= TL_FAULT_RUPTURE_TRIGGERED;

                const tl_node *rnd = &exec->active_plan.nodes[rn];
                out.active_node = rn;
                out.active_primitive = rnd->primitive;
                out.assurance_mode = (uint8_t)TL_ASSURANCE_DEGRADED;
                out.transition_kind = 3u; /* RUPTURE */
                out.fault_flags = exec->fault_flags;
                out.cmd_z_um = rpc->target_z_um;
                out.cmd_vz_um_s = rpc->target_vz_um_s;
                /* Hold lateral coordinate during recovery extraction until clear of rim (z > 32 mm) */
                out.cmd_y_um = ((rnd->primitive == TL_PRIM_RUPTURE_RECOVER ||
                                 rnd->primitive == TL_PRIM_SAFE_RETRACT) &&
                                measured_state->x[0] <= INT64_C(32000))
                               ? measured_state->x[2] : rpc->target_y_um;
                out.max_fz_mN = rpc->max_fz_mN;
                return out;
            } else {
                exec->assurance_mode = (uint8_t)TL_ASSURANCE_UNASSURED;
                exec->fault_flags |= TL_FAULT_ENTERED_UNASSURED;
                out.active_node = cur_idx;
                out.active_primitive = nd->primitive;
                out.assurance_mode = (uint8_t)TL_ASSURANCE_UNASSURED;
                out.transition_kind = 4u;
                out.fault_flags = exec->fault_flags;
                out.cmd_z_um = 118000;
                out.cmd_vz_um_s = 0;
                out.cmd_y_um = measured_state->x[2];
                out.max_fz_mN = 15000;
                return out;
            }
        }
    }

    /* Step 2: Advance local node tick */
    exec->node_tick++;

    /* Step 3: Evaluate outgoing conditional edges in strict precedence order.
     * Three-valued logic: ONLY fires when evidence_query == edge.required_truth (TRUE or FALSE).
     * UNKNOWN NEVER enables any edge! */
    if (!nd->is_invariant_terminal && nd->edge_count > 0u) {
        int best_edge = -1;
        uint8_t best_prec = 255u;

        for (uint32_t e = nd->first_edge; e < (uint32_t)nd->first_edge + nd->edge_count; ++e) {
            const tl_edge *ed = &exec->active_plan.edges[e];
            if (exec->node_tick < ed->earliest_tick || exec->node_tick > ed->latest_tick) {
                continue;
            }
            uint8_t tv = tl_evidence_query(&exec->evidence, ed->predicate, exec->generation,
                                           ed->evidence_contract, now_ns);
            if (tv == TL_TRUTH_UNKNOWN) {
                continue;
            }
            if (tv == ed->required_truth) {
                /* P0 #2: LIVE RUNTIME ENTRY GATE — never fire a conditional edge
                 * until actual physical state lies inside successor's certified entry polytope! */
                const tl_node *cand_nd = &exec->active_plan.nodes[ed->target];
                const tl_primitive_contract *cand_pc = tl_get_primitive(cand_nd->primitive);
                if (!cand_pc || !tl_point_in_polytope(measured_state, &cand_pc->entry)) {
                    continue;
                }
                if (best_edge < 0 || ed->precedence < best_prec) {
                    best_edge = (int)e;
                    best_prec = ed->precedence;
                }
            }
        }

        if (best_edge >= 0) {
            const tl_edge *ed = &exec->active_plan.edges[best_edge];
            uint16_t tgt = ed->target;
            const tl_node *tnd = &exec->active_plan.nodes[tgt];
            const tl_primitive_contract *tpc = tl_get_primitive(tnd->primitive);

            exec->active_node = tgt;
            exec->node_tick = 0u;
            out.active_node = tgt;
            out.active_primitive = tnd->primitive;
            out.assurance_mode = exec->assurance_mode;
            out.transition_kind = 1u; /* EDGE */
            out.edge_predicate = ed->predicate;
            out.fault_flags = exec->fault_flags;
            out.cmd_z_um = tpc->target_z_um;
            out.cmd_vz_um_s = tpc->target_vz_um_s;
            out.cmd_y_um = (tnd->primitive == TL_PRIM_SEATED_HOLD)
                           ? measured_state->x[2] : tpc->target_y_um;
            out.max_fz_mN = tpc->max_fz_mN;
            return out;
        }
    }

    /* Step 4: Omission-closed timeout transition when duration_ticks reached */
    if (exec->node_tick >= nd->duration_ticks) {
        if (nd->is_invariant_terminal) {
            /* Certified invariant terminal stays self-invariant indefinitely */
            exec->node_tick = nd->duration_ticks;
        } else {
            uint16_t nxt = nd->timeout_next;
            const tl_node *nnd = &exec->active_plan.nodes[nxt];
            const tl_primitive_contract *npc = tl_get_primitive(nnd->primitive);
            /* P0 #2: LIVE RUNTIME ENTRY GATE on timeout — verify actual physical state
             * satisfies successor's entry polytope before reporting NOMINAL! If outside
             * entry (e.g., excessive speed), trigger certified rupture_next (DEGRADED)
             * or honestly escalate to UNASSURED. */
            if (!npc || !tl_point_in_polytope(measured_state, &npc->entry)) {
                uint16_t rn = nd->rupture_next;
                const tl_node *rnd = &exec->active_plan.nodes[rn];
                const tl_primitive_contract *rpc = tl_get_primitive(rnd->primitive);
                if (rn != cur_idx && rpc && tl_point_in_polytope(measured_state, &rpc->entry)) {
                    exec->active_node = rn;
                    exec->node_tick = 0u;
                    exec->assurance_mode = (uint8_t)TL_ASSURANCE_DEGRADED;
                    exec->fault_flags |= TL_FAULT_RUPTURE_TRIGGERED;
                    out.active_node = rn;
                    out.active_primitive = rnd->primitive;
                    out.assurance_mode = (uint8_t)TL_ASSURANCE_DEGRADED;
                    out.transition_kind = 3u; /* RUPTURE fallback on entry miss */
                    out.fault_flags = exec->fault_flags;
                    out.cmd_z_um = rpc->target_z_um;
                    out.cmd_vz_um_s = rpc->target_vz_um_s;
                    out.cmd_y_um = ((rnd->primitive == TL_PRIM_RUPTURE_RECOVER ||
                                     rnd->primitive == TL_PRIM_SAFE_RETRACT) &&
                                    measured_state->x[0] <= INT64_C(32000))
                                   ? measured_state->x[2] : rpc->target_y_um;
                    out.max_fz_mN = rpc->max_fz_mN;
                    return out;
                }
                exec->assurance_mode = (uint8_t)TL_ASSURANCE_UNASSURED;
                exec->fault_flags |= TL_FAULT_ENTERED_UNASSURED;
                out.active_node = cur_idx;
                out.active_primitive = nd->primitive;
                out.assurance_mode = (uint8_t)TL_ASSURANCE_UNASSURED;
                out.transition_kind = 4u;
                out.fault_flags = exec->fault_flags;
                out.cmd_z_um = 118000;
                out.cmd_vz_um_s = 0;
                out.cmd_y_um = measured_state->x[2];
                out.max_fz_mN = 15000;
                return out;
            }
            exec->active_node = nxt;
            exec->node_tick = 0u;
            if (nnd->primitive == TL_PRIM_DECEL_BRAKE || nnd->primitive == TL_PRIM_SAFE_RETRACT) {
                exec->fault_flags |= TL_FAULT_TIMEOUT_FALLBACK;
            }
            out.active_node = nxt;
            out.active_primitive = nnd->primitive;
            out.assurance_mode = exec->assurance_mode;
            out.transition_kind = 2u; /* TIMEOUT */
            out.fault_flags = exec->fault_flags;
            out.cmd_z_um = npc->target_z_um;
            out.cmd_vz_um_s = npc->target_vz_um_s;
            out.cmd_y_um = (nnd->primitive == TL_PRIM_SEATED_HOLD ||
                            ((nnd->primitive == TL_PRIM_RUPTURE_RECOVER ||
                              nnd->primitive == TL_PRIM_SAFE_RETRACT) &&
                             measured_state->x[0] <= INT64_C(32000)))
                           ? measured_state->x[2] : npc->target_y_um;
            out.max_fz_mN = npc->max_fz_mN;
            return out;
        }
    }

    /* Step 5: Remain on active primitive */
    out.active_node = cur_idx;
    out.active_primitive = nd->primitive;
    out.assurance_mode = exec->assurance_mode;
    out.transition_kind = 0u; /* STAY */
    out.fault_flags = exec->fault_flags;
    out.cmd_z_um = pc->target_z_um;
    out.cmd_vz_um_s = pc->target_vz_um_s;
    out.cmd_y_um = (nd->primitive == TL_PRIM_SEATED_HOLD ||
                    ((nd->primitive == TL_PRIM_RUPTURE_RECOVER ||
                      nd->primitive == TL_PRIM_SAFE_RETRACT) &&
                     measured_state->x[0] <= INT64_C(32000)))
                   ? measured_state->x[2] : pc->target_y_um;
    out.max_fz_mN = pc->max_fz_mN;
    return out;
}
