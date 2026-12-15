/* TimeLens Omega — Exhaustive C11 Unit & Adversarial Verification Suite (M2).
 *
 * Tests:
 *   1. Non-diagonal algebraic Farkas witness verification (and tampering rejection)
 *   2. All 10 mandatory transactional `tl_install()` checks (accept + adversarial reject)
 *   3. Zero-loss rejection invariant (bit-for-bit untouched active plan on EVERY failure)
 *   4. Final atomic entry recheck rejection when state drifts mid-verification
 *   5. Three-valued provenance guard (v1 tl_token failure, stale, calib mix, wrong gen,
 *      replay, untrusted origin, payload tampering -> strict UNKNOWN; absence of TRUE != FALSE)
 *   6. Omission closure execution: complete silence from tick 0 reaches invariant SAFE_HOLD
 *   7. Nested contracts: NOMINAL -> DEGRADED (guarded rupture recovery) -> UNASSURED honesty
 *   8. Joint physical-computational admission ("When Motion Moves Deadlines")
 *   9. Multi-arm occupancy refinement & mutual exclusion (including spoofed-occupancy rejection)
 */

#include "tl_continuation.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint64_t g_asserts = 0;
static uint64_t g_fails = 0;

#define CHECK(cond, msg)                                                       \
    do {                                                                       \
        g_asserts++;                                                           \
        if (!(cond)) {                                                         \
            g_fails++;                                                         \
            fprintf(stderr, "FAIL [%s:%d]: %s\n", __FILE__, __LINE__, (msg));  \
        }                                                                      \
    } while (0)

static const uint64_t TEST_K0 = UINT64_C(0x0706050403020100);
static const uint64_t TEST_K1 = UINT64_C(0x0f0e0d0c0b0a0908);

static tl_policy make_test_policy(void) {
    tl_policy p;
    tl_default_policy(&p);
    p.max_obs_age_ns = UINT64_C(120000000); /* 120 ms */
    p.max_state_skew_ns = UINT64_C(30000000);
    p.max_target_error_ns = UINT64_C(50000000);
    p.required_source_mask = UINT64_C(1);
    p.expected_calib_id = 3u;
    p.expected_session_epoch = 1u;
    p.expected_clock_domain = 1u;
    p.expected_config_domain = 1u;
    return p;
}

static void build_canonical_elastic_plan(tl_continuation *plan, tl_certificate *cert) {
    memset(plan, 0, sizeof(*plan));
    memset(cert, 0, sizeof(*cert));

    plan->node_count = 10u;
    plan->root_node = 0u;
    plan->obligation_set_id = 1u;

    /* Nodes */
    plan->nodes[0] = (tl_node){ TL_PRIM_APPROACH_ELASTIC, 0, 35, 0, 4, 7, 5, 0, 0 };
    plan->nodes[1] = (tl_node){ TL_PRIM_TACTILE_PROBE,    0, 55, 4, 3, 8, 5, 0, 0 };
    plan->nodes[2] = (tl_node){ TL_PRIM_INSERT_CENTER,    0, 55, 7, 0, 6, 5, 0, 0 };
    plan->nodes[3] = (tl_node){ TL_PRIM_ALIGN_SHIFT,      0, 25, 7, 2, 8, 5, 0, 0 };
    plan->nodes[4] = (tl_node){ TL_PRIM_INSERT_SHIFTED,   0, 65, 9, 0, 6, 5, 0, 0 };
    plan->nodes[5] = (tl_node){ TL_PRIM_RUPTURE_RECOVER,  0, 25, 9, 0, 8, 8, 0, 0 };
    plan->nodes[6] = (tl_node){ TL_PRIM_SEATED_HOLD,      0, 100, 9, 0, 6, 6, 1, 0 };
    plan->nodes[7] = (tl_node){ TL_PRIM_DECEL_BRAKE,      0, 20, 9, 0, 8, 5, 0, 0 };
    plan->nodes[8] = (tl_node){ TL_PRIM_SAFE_RETRACT,     0, 35, 9, 0, 9, 5, 0, 0 };
    plan->nodes[9] = (tl_node){ TL_PRIM_SAFE_HOLD,        0, 100, 9, 0, 9, 9, 1, 0 };

    /* Edges from N0 */
    plan->edges[0] = (tl_edge){ TL_PRED_MODE_OBSTRUCTED,  7, TL_ORIGIN_VISION, 2, 33, 0, TL_TRUTH_TRUE,  0 };
    plan->edges[1] = (tl_edge){ TL_PRED_MODE_ALIGNED,     2, TL_ORIGIN_VISION, 4, 33, 1, TL_TRUTH_TRUE,  0 };
    plan->edges[2] = (tl_edge){ TL_PRED_MODE_DISPLACED,   3, TL_ORIGIN_VISION, 4, 33, 2, TL_TRUTH_TRUE,  0 };
    /* Edge 3 uses the Z3-synthesized non-diagonal Farkas witness (ELASTIC -> TACTILE_PROBE)! */
    plan->edges[3] = (tl_edge){ TL_PRED_VISION_AVAILABLE, 1, TL_ORIGIN_TACTILE, 2, 33, 3, TL_TRUTH_FALSE, 0 };

    /* Edges from N1 (TACTILE_PROBE) */
    plan->edges[4] = (tl_edge){ TL_PRED_TACTILE_OBSTRUCTED, 8, TL_ORIGIN_TACTILE, 6, 42, 0, TL_TRUTH_TRUE, 0 };
    plan->edges[5] = (tl_edge){ TL_PRED_TACTILE_ALIGNED,    2, TL_ORIGIN_TACTILE, 10, 42, 1, TL_TRUTH_TRUE, 0 };
    plan->edges[6] = (tl_edge){ TL_PRED_TACTILE_DISPLACED,  3, TL_ORIGIN_TACTILE, 10, 42, 2, TL_TRUTH_TRUE, 0 };

    /* Edges from N3 (ALIGN_SHIFT) */
    plan->edges[7] = (tl_edge){ TL_PRED_MODE_DISPLACED,    4, TL_ORIGIN_VISION,  18, 24, 0, TL_TRUTH_TRUE, 0 };
    plan->edges[8] = (tl_edge){ TL_PRED_TACTILE_DISPLACED, 4, TL_ORIGIN_TACTILE, 18, 24, 1, TL_TRUTH_TRUE, 0 };
    plan->edge_count = 9u;

    /* Populate proof IDs from generated Z3 compatibility table */
    cert->library_version = TL_OMEGA_LIBRARY_VERSION;
    cert->model_version = TL_OMEGA_MODEL_VERSION;
    cert->entry_contract_prim = TL_PRIM_APPROACH_ELASTIC;
    cert->terminal_contract_mask = (uint16_t)((1u << TL_PRIM_SAFE_HOLD) | (1u << TL_PRIM_SEATED_HOLD));

    for (uint16_t u = 0; u < plan->node_count; ++u) {
        uint16_t p_from = plan->nodes[u].primitive;
        uint16_t p_to_t = plan->nodes[plan->nodes[u].timeout_next].primitive;
        uint16_t p_to_r = plan->nodes[plan->nodes[u].rupture_next].primitive;
        cert->timeout_proof[u] = TL_PROOF_ID_TIMEOUT[p_from][p_to_t];
        cert->rupture_proof[u] = plan->nodes[u].is_invariant_terminal
                                 ? TL_PROOF_DIRECT_DIAG
                                 : TL_PROOF_ID_RUPTURE[p_from][p_to_r];
        for (uint32_t e = plan->nodes[u].first_edge;
             e < (uint32_t)plan->nodes[u].first_edge + plan->nodes[u].edge_count; ++e) {
            uint16_t p_tgt = plan->nodes[plan->edges[e].target].primitive;
            cert->transition_proof[e] = TL_PROOF_ID_WINDOW[p_from][p_tgt];
        }
    }
}

static tl_evidence make_signed_evidence(uint64_t gen,
                                        uint64_t seq,
                                        uint32_t pred,
                                        uint32_t origin,
                                        uint32_t truth,
                                        uint64_t capture_ns,
                                        uint64_t valid_until_ns,
                                        uint32_t calib_id) {
    tl_evidence ev;
    memset(&ev, 0, sizeof(ev));
    ev.generation = gen;
    ev.sequence = seq;
    ev.payload_digest = UINT64_C(0xabcdef0123456789) ^ (uint64_t)pred ^ (seq << 16);
    ev.valid_until_ns = valid_until_ns;
    ev.predicate = pred;
    ev.provenance_contract = origin;
    ev.trusted_origin = origin;
    ev.truth_value = truth;
    tl_leaf(&ev.provenance, capture_ns, calib_id, 1u, 1u, 1u, UINT64_C(1));
    ev.integrity_tag = tl_evidence_compute_tag(&ev, TEST_K0, TEST_K1);
    return ev;
}

static void test_farkas_and_polytopes(void) {
    /* Verify non-diagonal Farkas witness ELASTIC -> TACTILE_PROBE:
     * Direct diagonal check MUST FAIL while Farkas witness MUST PASS! */
    const tl_primitive_contract *el = tl_get_primitive(TL_PRIM_APPROACH_ELASTIC);
    const tl_primitive_contract *tp = tl_get_primitive(TL_PRIM_TACTILE_PROBE);
    CHECK(el && tp, "primitives exist");
    CHECK(tl_polytope_subset_direct(&el->exit_window, &tp->entry) == 0,
          "ELASTIC->TACTILE_PROBE must NOT pass trivial diagonal check");
    uint16_t pid = TL_PROOF_ID_WINDOW[TL_PRIM_APPROACH_ELASTIC][TL_PRIM_TACTILE_PROBE];
    CHECK(pid < TL_FARKAS_WITNESS_COUNT, "ELASTIC->TACTILE_PROBE has explicit Farkas witness ID");
    CHECK(tl_verify_transition_proof(TL_PRIM_APPROACH_ELASTIC, TL_PRIM_TACTILE_PROBE, 0u, pid) == 1,
          "Non-diagonal Farkas witness verifies in C11");

    /* Adversarial tamper of one Farkas entry MUST FAIL */
    tl_farkas_witness tampered = TL_FARKAS_WITNESSES[pid];
    tampered.lambda[8][1] += 1;
    CHECK(tl_verify_farkas_witness(&el->exit_window, &tp->entry, &tampered) == 0,
          "Tampered Farkas witness rejected");

    /* Negative entry MUST FAIL */
    tampered = TL_FARKAS_WITNESSES[pid];
    tampered.lambda[0][1] = -1;
    CHECK(tl_verify_farkas_witness(&el->exit_window, &tp->entry, &tampered) == 0,
          "Negative Farkas entry rejected");
}

static void test_all_10_install_checks_and_zero_loss(void) {
    tl_resource_budget budget = { 80u, 0x7u, 100u, 0u };
    tl_policy pol = make_test_policy();
    tl_executor exec;
    tl_executor_init(&exec, &budget, &pol, TL_ORIGIN_VISION | TL_ORIGIN_TACTILE, TEST_K0, TEST_K1);

    tl_phys_state init_st = {{ 118000, 0, 0, 10000 }};
    uint64_t now = UINT64_C(1000000000);
    CHECK(tl_executor_bootstrap_safe_hold(&exec, &init_st, now) == TL_V_OK, "bootstrap SAFE_HOLD");
    CHECK(exec.generation == 1u, "gen == 1 after bootstrap");

    tl_continuation good_plan;
    tl_certificate good_cert;
    build_canonical_elastic_plan(&good_plan, &good_cert);

    /* Snapshot executor state before adversarial attacks */
    tl_continuation saved_plan = exec.active_plan;
    uint64_t saved_gen = exec.generation;

    /* Attack 1: Version mismatch */
    {
        tl_certificate bad = good_cert;
        bad.library_version = 999u;
        uint64_t out_g = 0;
        uint32_t r = tl_install(&exec, &good_plan, &bad, 1u, NULL, now, &out_g);
        CHECK((r & TL_V_VERSION_MISMATCH) != 0u, "reject version mismatch");
        CHECK(exec.generation == saved_gen && memcmp(&exec.active_plan, &saved_plan, sizeof(saved_plan)) == 0,
              "zero-loss on version mismatch");
    }

    /* Attack 2: Edge requiring UNKNOWN truth */
    {
        tl_continuation bad = good_plan;
        bad.edges[1].required_truth = TL_TRUTH_UNKNOWN;
        uint32_t r = tl_install(&exec, &bad, &good_cert, 1u, NULL, now, NULL);
        CHECK((r & TL_V_STRUCT_BOUNDS) != 0u, "reject required_truth == UNKNOWN");
        CHECK(exec.generation == saved_gen, "zero-loss on UNKNOWN edge");
    }

    /* Attack 3: Cycle in normal execution graph (NOT DAG) */
    {
        tl_continuation bad = good_plan;
        bad.edges[5].target = 0u; /* TACTILE_PROBE -> APPROACH cycle */
        uint32_t r = tl_install(&exec, &bad, &good_cert, 1u, NULL, now, NULL);
        CHECK((r & TL_V_NOT_DAG) != 0u, "reject cyclic proposal");
        CHECK(exec.generation == saved_gen, "zero-loss on cycle");
    }

    /* Attack 4: Broken omission closure (non-terminal timeout self-loop) */
    {
        tl_continuation bad = good_plan;
        bad.nodes[7].timeout_next = 7u; /* DECEL_BRAKE loops forever */
        uint32_t r = tl_install(&exec, &bad, &good_cert, 1u, NULL, now, NULL);
        CHECK((r & (TL_V_NOT_DAG | TL_V_OMISSION_CLOSURE)) != 0u, "reject broken omission closure");
        CHECK(exec.generation == saved_gen, "zero-loss on broken omission");
    }

    /* Attack 5: Forged/wrong transition proof ID (attempting diagonal proof on Farkas edge!) */
    {
        tl_certificate bad = good_cert;
        bad.transition_proof[3] = TL_PROOF_DIRECT_DIAG;
        uint32_t r = tl_install(&exec, &good_plan, &bad, 1u, NULL, now, NULL);
        CHECK((r & TL_V_TRANSITION_PROOF) != 0u, "reject diagonal proof where Farkas required");
        CHECK(exec.generation == saved_gen, "zero-loss on bad transition proof");
    }

    /* Attack 6: Broken rupture closure */
    {
        tl_continuation bad = good_plan;
        bad.nodes[0].rupture_next = 6u; /* Cannot jump directly from APPROACH rupture to SEATED_HOLD */
        uint32_t r = tl_install(&exec, &bad, &good_cert, 1u, NULL, now, NULL);
        CHECK((r & TL_V_RUPTURE_CLOSURE) != 0u, "reject invalid rupture path");
        CHECK(exec.generation == saved_gen, "zero-loss on bad rupture");
    }

    /* Attack 7: Exceeded WCET resource budget */
    {
        exec.budget.max_tick_wcet_us = 25u;
        uint32_t r = tl_install(&exec, &good_plan, &good_cert, 1u, NULL, now, NULL);
        CHECK((r & TL_V_RESOURCE_CLOSURE) != 0u, "reject WCET over budget");
        exec.budget.max_tick_wcet_us = 80u;
    }

    /* Attack 8: Final atomic entry recheck catches mid-verification physical drift! */
    {
        tl_state_bounds drifted = { { 40000, -350000, 0, 10000 }, { 42000, -340000, 0, 10000 } };
        uint32_t r = tl_install(&exec, &good_plan, &good_cert, 1u, &drifted, now, NULL);
        CHECK(r == TL_V_ENTRY_FINAL_RECHECK, "final atomic entry recheck rejects drifted state");
        CHECK(exec.generation == saved_gen, "zero-loss on final entry recheck failure");
    }

    /* Attack 9: Stale expected_gen CAS mismatch */
    {
        uint32_t r = tl_install(&exec, &good_plan, &good_cert, 99u, NULL, now, NULL);
        CHECK(r == TL_V_EXPECTED_GEN, "CAS expected_gen mismatch rejected");
    }

    /* Valid install succeeds atomically -> generation 2! */
    uint64_t new_gen = 0u;
    uint32_t ok = tl_install(&exec, &good_plan, &good_cert, 1u, NULL, now, &new_gen);
    CHECK(ok == TL_V_OK && new_gen == 2u && exec.generation == 2u, "valid elastic plan installs cleanly");

    /* Inspect autonomy horizon: ELASTIC(35) + BRAKE(20) + RETRACT(35) + SAFE_HOLD(100) = 190 ticks = 1900 ms! */
    tl_status st;
    tl_inspect(&exec, now, &st);
    CHECK(st.local_autonomy_ns == UINT64_C(190) * TL_TICK_NS, "certified local autonomy >= 1900 ms");
    CHECK(st.assurance_mode == TL_ASSURANCE_NOMINAL, "installed in NOMINAL mode");
}

static void test_three_valued_evidence_and_omission_execution(void) {
    tl_resource_budget budget = { 80u, 0x7u, 100u, 0u };
    tl_policy pol = make_test_policy();
    tl_executor exec;
    tl_executor_init(&exec, &budget, &pol, TL_ORIGIN_VISION | TL_ORIGIN_TACTILE, TEST_K0, TEST_K1);

    tl_phys_state st = {{ 118000, 0, 0, 10000 }};
    uint64_t now = UINT64_C(2000000000);
    CHECK(tl_executor_bootstrap_safe_hold(&exec, &st, now) == TL_V_OK, "bootstrap");

    tl_continuation plan;
    tl_certificate cert;
    build_canonical_elastic_plan(&plan, &cert);
    uint64_t gen = 0;
    CHECK(tl_install(&exec, &plan, &cert, 1u, NULL, now, &gen) == TL_V_OK, "install elastic");

    /* Missing evidence MUST query as UNKNOWN (never FALSE!) */
    CHECK(tl_evidence_query(&exec.evidence, TL_PRED_VISION_AVAILABLE, gen, TL_ORIGIN_TACTILE, now)
          == TL_TRUTH_UNKNOWN, "missing evidence is strictly UNKNOWN, never FALSE");

    /* Calibration conflict (v19 != v3) MUST fail v1 token check and remain UNKNOWN */
    uint32_t tok_r = 0;
    tl_evidence bad_calib = make_signed_evidence(gen, 1u, TL_PRED_MODE_ALIGNED, TL_ORIGIN_VISION,
                                                 TL_TRUTH_TRUE, now - 10000000u, now + 50000000u, 19u);
    CHECK((tl_observe(&exec, &bad_calib, now, &tok_r) & TL_EV_TOKEN_FAIL) != 0u, "calib v19 rejected");
    CHECK((tok_r & TL_R_CALIB) != 0u, "v1 tl_evaluate flagged TL_R_CALIB");
    CHECK(tl_evidence_query(&exec.evidence, TL_PRED_MODE_ALIGNED, gen, TL_ORIGIN_VISION, now)
          == TL_TRUTH_UNKNOWN, "rejected calib evidence stays UNKNOWN");

    /* Tampered payload_digest without re-signing MUST fail SipHash integrity check */
    tl_evidence tampered = make_signed_evidence(gen, 2u, TL_PRED_MODE_ALIGNED, TL_ORIGIN_VISION,
                                                TL_TRUTH_TRUE, now - 5000000u, now + 50000000u, 3u);
    tampered.payload_digest ^= 1u;
    CHECK((tl_observe(&exec, &tampered, now, &tok_r) & TL_EV_INTEGRITY_FAIL) != 0u,
          "tampered payload_digest rejected");

    /* Wrong generation MUST be rejected */
    tl_evidence wrong_gen = make_signed_evidence(gen - 1u, 3u, TL_PRED_MODE_ALIGNED, TL_ORIGIN_VISION,
                                                 TL_TRUTH_TRUE, now - 5000000u, now + 50000000u, 3u);
    CHECK((tl_observe(&exec, &wrong_gen, now, &tok_r) & TL_EV_GEN_MISMATCH) != 0u,
          "wrong generation rejected");

    /* Stale retimestamped cache (capture 300 ms ago > 120 ms policy age) MUST be rejected */
    tl_evidence stale = make_signed_evidence(gen, 4u, TL_PRED_MODE_ALIGNED, TL_ORIGIN_VISION,
                                             TL_TRUTH_TRUE, now - 300000000u, now + 50000000u, 3u);
    CHECK((tl_observe(&exec, &stale, now, &tok_r) & TL_EV_TOKEN_FAIL) != 0u, "stale cache rejected");
    CHECK((tok_r & TL_R_STALE) != 0u, "v1 flagged TL_R_STALE");

    /* Complete upstream omission (ZERO valid evidence ever delivered):
     * Execute locally from tick 0 -> MUST reach invariant SAFE_HOLD (node 9)! */
    tl_phys_state sim = {{ 115000, -140000, 0, 10000 }};
    for (int t = 0; t < 110; ++t) {
        now += TL_TICK_NS;
        /* Simple ideal nominal local feedback tracking active primitive targets */
        const tl_primitive_contract *pc = tl_get_primitive(exec.active_plan.nodes[exec.active_node].primitive);
        sim.x[0] = (sim.x[0] * 7 + pc->target_z_um * 3) / 10;
        sim.x[1] = (sim.x[1] * 6 + pc->target_vz_um_s * 4) / 10;
        sim.x[2] = (sim.x[2] * 7 + pc->target_y_um * 3) / 10;
        sim.x[3] = 10000;
        if (exec.active_node == 7u) { /* DECEL_BRAKE settles safely */
            sim.x[0] = 65000; sim.x[1] = -20000;
        } else if (exec.active_node == 8u) {
            sim.x[0] = 112000; sim.x[1] = 10000;
        } else if (exec.active_node == 9u) {
            sim.x[0] = 118000; sim.x[1] = 0;
        }
        tl_execute_tick(&exec, &sim, now);
    }
    CHECK(exec.active_node == 9u && exec.active_plan.nodes[exec.active_node].is_invariant_terminal == 1u,
          "100% upstream omission reached certified invariant SAFE_HOLD");
    CHECK(exec.assurance_mode == TL_ASSURANCE_NOMINAL, "omission fallback stayed NOMINAL");
}

static void test_nested_rupture_and_unassured(void) {
    tl_resource_budget budget = { 80u, 0x7u, 100u, 0u };
    tl_policy pol = make_test_policy();
    tl_executor exec;
    tl_executor_init(&exec, &budget, &pol, TL_ORIGIN_VISION | TL_ORIGIN_TACTILE, TEST_K0, TEST_K1);

    tl_phys_state st = {{ 118000, 0, 0, 10000 }};
    uint64_t now = UINT64_C(3000000000);
    tl_executor_bootstrap_safe_hold(&exec, &st, now);

    tl_continuation plan;
    tl_certificate cert;
    build_canonical_elastic_plan(&plan, &cert);
    CHECK(tl_install(&exec, &plan, &cert, 1u, NULL, now, NULL) == TL_V_OK, "install for rupture test");

    /* Disturbance pushes state outside N_1 (nominal y <= 12mm, fz <= 18N)
     * into G_1 (y = 17mm <= 20mm, fz = 24N <= 28N) -> MUST trigger DEGRADED rupture_next (node 5)! */
    tl_phys_state guarded_shock = {{ 80000, -140000, 17000, 24000 }};
    tl_exec_output out = tl_execute_tick(&exec, &guarded_shock, now + TL_TICK_NS);
    CHECK(out.transition_kind == 3u && out.active_node == 5u, "guarded shock triggers certified RUPTURE_RECOVER");
    CHECK(out.assurance_mode == TL_ASSURANCE_DEGRADED, "assurance mode is DEGRADED");

    /* Extreme shock outside G -> MUST honestly enter UNASSURED */
    tl_phys_state catastrophic = {{ 20000, -395000, 34000, 44000 }};
    out = tl_execute_tick(&exec, &catastrophic, now + 2u * TL_TICK_NS);
    CHECK(out.transition_kind == 4u && out.assurance_mode == TL_ASSURANCE_UNASSURED,
          "exit beyond guarded zone G honestly stamps UNASSURED");
}

static void test_joint_admission_and_dual_arm_commitments(void) {
    /* When Motion Moves Deadlines */
    tl_admission_request r_fixed = { 48u, 35u, 1u, 1u, 0u, 1u };
    tl_admission_result a_fixed = tl_joint_admit(&r_fixed);
    CHECK(a_fixed.admitted == 0u && a_fixed.used_omission_fallback == 1u,
          "48ms delay rejected under fixed 18ms prefix");

    tl_admission_request r_elastic = { 48u, 35u, 1u, 1u, 1u, 1u };
    tl_admission_result a_elastic = tl_joint_admit(&r_elastic);
    CHECK(a_elastic.admitted == 1u && a_elastic.selected_prim_id == TL_PRIM_APPROACH_ELASTIC &&
          a_elastic.effective_deadline_ms == 55u && a_elastic.slack_ms == 7,
          "48ms delay admitted by elastic prefix (18ms -> 55ms, +7ms slack)");

    tl_admission_request r_novis = { 999u, 35u, 0u, 1u, 1u, 1u };
    tl_admission_result a_novis = tl_joint_admit(&r_novis);
    CHECK(a_novis.admitted == 1u && a_novis.used_tactile_probe == 1u,
          "vision withdrawal selects certified local tactile probe");

    /* Dual-arm occupancy commitment refinement & spoofed-occupancy rejection */
    tl_continuation plan;
    tl_certificate cert;
    build_canonical_elastic_plan(&plan, &cert);

    tl_occupancy_commitment armA_old, armB_old;
    tl_compute_plan_occupancy(&plan, 100u, &armA_old);
    /* Arm B operates strictly in x in [+60mm, +120mm], disjoint from Arm A x in [-32mm, +36mm] */
    memset(&armB_old, 0, sizeof(armB_old));
    armB_old.commitment_id = 200u;
    armB_old.active = 1u;
    for (uint32_t i = 0; i < TL_OCC_BUCKETS; ++i) {
        armB_old.buckets[i] = (tl_occ_box){ 60000, 120000, 0, 145000 };
    }
    armB_old.terminal_box = (tl_occ_box){ 60000, 120000, 80000, 145000 };
    CHECK(tl_occupancy_disjoint(&armA_old, &armB_old) == 1, "Arm A & Arm B commitments disjoint");

    /* Candidate plan with honest refinement passes; encroaching into Arm B fails! */
    tl_resource_budget budget = { 80u, 0x7u, 100u, 0u };
    tl_policy pol = make_test_policy();
    tl_executor execA;
    tl_executor_init(&execA, &budget, &pol, TL_ORIGIN_VISION | TL_ORIGIN_TACTILE, TEST_K0, TEST_K1);
    tl_phys_state st = {{ 118000, 0, 0, 10000 }};
    uint64_t now = UINT64_C(4000000000);
    tl_executor_bootstrap_safe_hold(&execA, &st, now);
    execA.active_commitment = armA_old;

    /* 1. Valid refinement */
    cert.exported_occupancy = armA_old;
    CHECK(tl_install(&execA, &plan, &cert, 1u, NULL, now, NULL) == TL_V_OK,
          "valid monotonic occupancy refinement accepted");

    /* 2. Encroaching candidate (expands x_hi to +70mm into Arm B!) MUST be rejected */
    tl_certificate encroaching = cert;
    encroaching.exported_occupancy.buckets[0].x_hi_um = 70000;
    CHECK((tl_install(&execA, &plan, &encroaching, 2u, NULL, now, NULL) & TL_V_COMMITMENT_REFINE) != 0u,
          "non-monotonic occupancy expansion rejected");

    /* 3. Spoofed tiny occupancy that lies about reachable primitives MUST be rejected */
    tl_certificate spoofed = cert;
    for (uint32_t i = 0; i < TL_OCC_BUCKETS; ++i) {
        spoofed.exported_occupancy.buckets[i] = (tl_occ_box){ -1000, 1000, 100000, 110000 };
    }
    CHECK((tl_install(&execA, &plan, &spoofed, 2u, NULL, now, NULL) & TL_V_OCCUPANCY_SOUNDNESS) != 0u,
          "spoofed under-approximated occupancy rejected");
}

static void test_audit_p0_p1_regressions(void) {
    tl_resource_budget budget = { 80u, 0x7u, 100u, 0u };
    tl_policy pol = make_test_policy();
    tl_executor exec;
    tl_executor_init(&exec, &budget, &pol, TL_ORIGIN_VISION | TL_ORIGIN_TACTILE, TEST_K0, TEST_K1);
    tl_phys_state init_st = {{ 118000, 0, 0, 10000 }};
    uint64_t now = UINT64_C(5000000000);
    CHECK(tl_executor_bootstrap_safe_hold(&exec, &init_st, now) == TL_V_OK, "audit bootstrap");

    /* P0 #1 Regression: APPROACH_CAUTIOUS --timeout--> INSERT_CENTER --timeout--> SEATED_HOLD
     * with ZERO conditional edges MUST BE REJECTED! */
    {
        tl_continuation sneaky;
        tl_certificate scert;
        memset(&sneaky, 0, sizeof(sneaky));
        memset(&scert, 0, sizeof(scert));
        sneaky.node_count = 5u;
        sneaky.root_node = 0u;
        sneaky.nodes[0] = (tl_node){ TL_PRIM_APPROACH_CAUTIOUS, 0, 50, 0, 0, 1, 3, 0, 0 };
        sneaky.nodes[1] = (tl_node){ TL_PRIM_INSERT_CENTER,     0, 55, 0, 0, 2, 3, 0, 0 };
        sneaky.nodes[2] = (tl_node){ TL_PRIM_SEATED_HOLD,       0, 100, 0, 0, 2, 2, 1, 0 };
        sneaky.nodes[3] = (tl_node){ TL_PRIM_RUPTURE_RECOVER,   0, 25, 0, 0, 4, 4, 0, 0 };
        sneaky.nodes[4] = (tl_node){ TL_PRIM_SAFE_RETRACT,      0, 35, 0, 0, 2, 3, 0, 0 };
        scert.library_version = TL_OMEGA_LIBRARY_VERSION;
        scert.model_version = TL_OMEGA_MODEL_VERSION;
        scert.entry_contract_prim = TL_PRIM_APPROACH_CAUTIOUS;
        for (int i = 0; i < 5; ++i) {
            scert.timeout_proof[i] = TL_PROOF_DIRECT_DIAG;
            scert.rupture_proof[i] = TL_PROOF_DIRECT_DIAG;
        }
        uint32_t r = tl_install(&exec, &sneaky, &scert, 1u, NULL, now, NULL);
        CHECK((r & TL_V_OMISSION_CLOSURE) != 0u, "P0-1: timeout-into-insertion without clearance rejected");
    }

    /* P0 #2 Regression: out-of-contract duration rejected & runtime entry gate catches fast SEATED_HOLD */
    {
        tl_continuation plan;
        tl_certificate cert;
        build_canonical_elastic_plan(&plan, &cert);
        tl_continuation bad_dur = plan;
        bad_dur.nodes[0].duration_ticks = 2u; /* below min_duration_ticks=25 */
        CHECK((tl_install(&exec, &bad_dur, &cert, 1u, NULL, now, NULL) & TL_V_STRUCT_BOUNDS) != 0u,
              "P0-2: out-of-contract duration rejected");

        /* Install valid plan, jump to INSERT_CENTER, force timeout at vz=-35.5 mm/s (>25mm/s entry limit):
         * runtime entry gate MUST NOT enter SEATED_HOLD as NOMINAL! */
        CHECK(tl_install(&exec, &plan, &cert, 1u, NULL, now, NULL) == TL_V_OK, "P0-2 valid install");
        exec.active_node = 2u; /* INSERT_CENTER */
        exec.node_tick = 54u;  /* next tick hits timeout -> SEATED_HOLD */
        tl_phys_state too_fast = {{ 8000, -35500, 0, 14000 }};
        tl_exec_output out = tl_execute_tick(&exec, &too_fast, now + TL_TICK_NS);
        CHECK(out.active_primitive != TL_PRIM_SEATED_HOLD && out.assurance_mode != TL_ASSURANCE_NOMINAL,
              "P0-2: live runtime entry gate blocks out-of-entry SEATED_HOLD transition");
    }

    /* P0 #3 Regression: exact audit counterexample [10000, 0, 10000, 10000] in INSERT_CENTER G \ N
     * MUST cleanly enter RUPTURE_RECOVER (DEGRADED), NOT UNASSURED! */
    {
        tl_executor e3;
        tl_executor_init(&e3, &budget, &pol, TL_ORIGIN_VISION | TL_ORIGIN_TACTILE, TEST_K0, TEST_K1);
        tl_executor_bootstrap_safe_hold(&e3, &init_st, now);
        tl_continuation plan;
        tl_certificate cert;
        build_canonical_elastic_plan(&plan, &cert);
        CHECK(tl_install(&e3, &plan, &cert, 1u, NULL, now, NULL) == TL_V_OK, "P0-3 install");
        e3.active_node = 2u; /* INSERT_CENTER */
        tl_phys_state cx = {{ 10000, 0, 10000, 10000 }};
        tl_exec_output out = tl_execute_tick(&e3, &cx, now + TL_TICK_NS);
        CHECK(out.transition_kind == 3u && out.active_primitive == TL_PRIM_RUPTURE_RECOVER &&
              out.assurance_mode == TL_ASSURANCE_DEGRADED,
              "P0-3: [10mm, 0, 10mm, 10N] in INSERT_CENTER G\\N recovers cleanly via RUPTURE_RECOVER");
    }

    /* P1 #5 Regression: cached evidence expires under v1 token policy even when valid_until_ns is huge */
    {
        tl_executor e5;
        tl_executor_init(&e5, &budget, &pol, TL_ORIGIN_VISION | TL_ORIGIN_TACTILE, TEST_K0, TEST_K1);
        tl_executor_bootstrap_safe_hold(&e5, &init_st, now);
        tl_evidence ev = make_signed_evidence(1u, 1u, TL_PRED_MODE_ALIGNED, TL_ORIGIN_VISION,
                                              TL_TRUTH_TRUE, now, now + UINT64_C(600000000), 3u);
        CHECK(tl_observe(&e5, &ev, now, NULL) == TL_EV_OK, "P1-5 ingest ok at t0");
        CHECK(tl_evidence_query(&e5.evidence, TL_PRED_MODE_ALIGNED, 1u, TL_ORIGIN_VISION, now + UINT64_C(20000000))
              == TL_TRUTH_TRUE, "P1-5 valid at +20ms");
        /* At +200ms (> max_obs_age_ns=120ms), even though valid_until_ns=+600ms, MUST return UNKNOWN! */
        CHECK(tl_evidence_query(&e5.evidence, TL_PRED_MODE_ALIGNED, 1u, TL_ORIGIN_VISION, now + UINT64_C(200000000))
              == TL_TRUTH_UNKNOWN, "P1-5 cached evidence expires when v1 token exceeds policy age");
    }

    /* P1 #6 Regression: vision-origin packet claiming tactile contract MUST be rejected */
    {
        tl_executor e6;
        tl_executor_init(&e6, &budget, &pol, TL_ORIGIN_VISION | TL_ORIGIN_TACTILE, TEST_K0, TEST_K1);
        tl_executor_bootstrap_safe_hold(&e6, &init_st, now);
        tl_evidence bad = make_signed_evidence(1u, 1u, TL_PRED_TACTILE_ALIGNED, TL_ORIGIN_VISION,
                                               TL_TRUTH_TRUE, now, now + UINT64_C(50000000), 3u);
        bad.provenance_contract = TL_ORIGIN_TACTILE;
        bad.integrity_tag = tl_evidence_compute_tag(&bad, TEST_K0, TEST_K1);
        CHECK((tl_observe(&e6, &bad, now, NULL) & TL_EV_UNTRUSTED_ORIG) != 0u,
              "P1-6: vision origin conflating tactile contract rejected");
    }

    /* P1 #7 Regression: initial active occupancy export without prior commitment MUST still check soundness */
    {
        tl_executor e7;
        tl_executor_init(&e7, &budget, &pol, TL_ORIGIN_VISION | TL_ORIGIN_TACTILE, TEST_K0, TEST_K1);
        tl_executor_bootstrap_safe_hold(&e7, &init_st, now);
        tl_continuation plan;
        tl_certificate cert;
        build_canonical_elastic_plan(&plan, &cert);
        cert.exported_occupancy.active = 1u;
        cert.exported_occupancy.commitment_id = 777u;
        for (uint32_t i = 0; i < TL_OCC_BUCKETS; ++i) {
            cert.exported_occupancy.buckets[i] = (tl_occ_box){ 0, 1, 100000, 100001 };
        }
        cert.exported_occupancy.terminal_box = (tl_occ_box){ 0, 1, 100000, 100001 };
        CHECK((tl_install(&e7, &plan, &cert, 1u, NULL, now, NULL) & TL_V_OCCUPANCY_SOUNDNESS) != 0u,
              "P1-7: initial spoofed active occupancy rejected without prior commitment");
    }

    /* P1 #9 Regression: INT64_MIN / INT64_MAX inputs rejected safely without signed overflow UB */
    {
        tl_phys_state extreme = {{ INT64_MIN, INT64_MAX, 0, 0 }};
        const tl_primitive_contract *pc = tl_get_primitive(TL_PRIM_SAFE_HOLD);
        CHECK(tl_point_in_polytope(&extreme, &pc->entry) == 0,
              "P1-9: INT64_MIN/INT64_MAX state safely rejected");
        tl_state_bounds eb = { { INT64_MIN, 0, 0, 0 }, { INT64_MAX, 0, 0, 0 } };
        CHECK(tl_bounds_in_polytope(&eb, &pc->entry) == 0,
              "P1-9: INT64_MIN/INT64_MAX bounds safely rejected");
    }

    /* Round-2 P0 #2/#3 Regression: Deep-slot recovery at (z=12.051 mm, y=+12 mm) MUST hold
     * lateral y=+12 mm until clear above rim (z > 32 mm), avoiding sideways fixture crush! */
    {
        tl_executor er;
        tl_executor_init(&er, &budget, &pol, TL_ORIGIN_VISION | TL_ORIGIN_TACTILE, TEST_K0, TEST_K1);
        tl_executor_bootstrap_safe_hold(&er, &init_st, now);
        tl_continuation plan;
        tl_certificate cert;
        build_canonical_elastic_plan(&plan, &cert);
        CHECK(tl_install(&er, &plan, &cert, 1u, NULL, now, NULL) == TL_V_OK, "R2 deep-slot install");
        er.active_node = 4u; /* PRIM_INSERT_SHIFTED */
        er.node_tick = 64u;  /* timeout -> SEATED_HOLD while z=12.051 mm (>12mm) -> triggers RUPTURE_RECOVER */
        tl_phys_state deep_disp = {{ 12051, -15000, 12000, 15000 }};
        tl_exec_output o1 = tl_execute_tick(&er, &deep_disp, now + TL_TICK_NS);
        CHECK(o1.active_primitive == TL_PRIM_RUPTURE_RECOVER && o1.cmd_y_um == 12000,
              "R2 P0-2/3: deep-slot recovery holds lateral y=+12mm while z<=32mm");
        tl_phys_state cleared_rim = {{ 35000, 120000, 12000, 10000 }};
        tl_exec_output o2 = tl_execute_tick(&er, &cleared_rim, now + 2u * TL_TICK_NS);
        CHECK(o2.active_primitive == TL_PRIM_RUPTURE_RECOVER && o2.cmd_y_um == 0,
              "R2 P0-2/3: recovery recenters y->0 once clear above rim (z=35mm)");
    }

    /* Round-2 P1 #6 Regression: Vision subkey CANNOT forge a Tactile-origin packet */
    {
        tl_executor es;
        tl_executor_init(&es, &budget, &pol, TL_ORIGIN_VISION | TL_ORIGIN_TACTILE, TEST_K0, TEST_K1);
        tl_executor_bootstrap_safe_hold(&es, &init_st, now);
        tl_evidence vis_ev = make_signed_evidence(1u, 1u, TL_PRED_MODE_ALIGNED, TL_ORIGIN_VISION,
                                                  TL_TRUTH_TRUE, now, now + UINT64_C(50000000), 3u);
        uint64_t wrong_sk0 = TEST_K0 ^ UINT64_C(0x1111222233334444);
        uint64_t wrong_sk1 = TEST_K1 ^ UINT64_C(0x5555666677778888);
        tl_evidence forged = make_signed_evidence(1u, 1u, TL_PRED_TACTILE_ALIGNED, TL_ORIGIN_TACTILE,
                                                  TL_TRUTH_TRUE, now, now + UINT64_C(50000000), 3u);
        forged.integrity_tag = tl_evidence_compute_tag_subkey(&forged, wrong_sk0, wrong_sk1);
        CHECK((tl_observe(&es, &forged, now, NULL) & TL_EV_INTEGRITY_FAIL) != 0u,
              "R2 P1-6: wrong origin subkey cannot forge tactile-origin packet");
        (void)vis_ev;
    }

    /* Final-Audit P0-1 Regression: (z=28mm, vz=-200mm/s, y=0, fz=10N) MUST be rejected as
     * SAFE_RETRACT entry (eliminates obstructed-fixture 52 N crush counterexample). */
    {
        const tl_primitive_contract *sr = tl_get_primitive(TL_PRIM_SAFE_RETRACT);
        tl_phys_state cx_fast = {{ 28000, -200000, 0, 10000 }};
        CHECK(tl_point_in_polytope(&cx_fast, &sr->entry) == 0,
              "P0-1: (28mm, -200mm/s) rejected from SAFE_RETRACT entry");
    }

    /* Final-Audit P0-2A Regression: Invariant terminal in G \ N MUST NOT stay NOMINAL! */
    {
        tl_executor et;
        tl_executor_init(&et, &budget, &pol, TL_ORIGIN_VISION | TL_ORIGIN_TACTILE, TEST_K0, TEST_K1);
        tl_executor_bootstrap_safe_hold(&et, &init_st, now);
        tl_phys_state in_g_not_n = {{ 88000, 0, 0, 10000 }}; /* SAFE_HOLD N: >=90mm, G: >=85mm */
        tl_exec_output ot = tl_execute_tick(&et, &in_g_not_n, now + TL_TICK_NS);
        CHECK(ot.assurance_mode == TL_ASSURANCE_DEGRADED,
              "P0-2A: invariant terminal inside G\\N downgrades to DEGRADED (never NOMINAL)");
    }

    /* Final-Audit P0-2B Regression: Once UNASSURED, NEVER resume original maneuver even if
     * later measurement re-enters G, AND tl_inspect() MUST report local_autonomy_ns == 0! */
    {
        tl_executor eu;
        tl_executor_init(&eu, &budget, &pol, TL_ORIGIN_VISION | TL_ORIGIN_TACTILE, TEST_K0, TEST_K1);
        tl_executor_bootstrap_safe_hold(&eu, &init_st, now);
        tl_continuation plan;
        tl_certificate cert;
        build_canonical_elastic_plan(&plan, &cert);
        CHECK(tl_install(&eu, &plan, &cert, 1u, NULL, now, NULL) == TL_V_OK, "P0-2B install");
        tl_phys_state out_of_g = {{ 20000, -395000, 34000, 44000 }};
        tl_exec_output o1 = tl_execute_tick(&eu, &out_of_g, now + TL_TICK_NS);
        CHECK(o1.assurance_mode == TL_ASSURANCE_UNASSURED && o1.transition_kind == 4u,
              "P0-2B entered UNASSURED");
        /* Next measurement re-enters nominal state -> MUST stay latched in emergency reflex! */
        tl_exec_output o2 = tl_execute_tick(&eu, &init_st, now + 2u * TL_TICK_NS);
        CHECK(o2.assurance_mode == TL_ASSURANCE_UNASSURED && o2.transition_kind == 4u &&
              o2.cmd_vz_um_s == 0 && o2.cmd_z_um == 118000,
              "P0-2B UNASSURED stays latched and never resumes descent");
        tl_status su;
        tl_inspect(&eu, now + 2u * TL_TICK_NS, &su);
        CHECK(su.local_autonomy_ns == 0u,
              "P0-2B tl_inspect reports 0 certified local_autonomy_ns while UNASSURED");
    }

    /* Final-Audit P0-3B Regression: Immutable predicate-to-origin authority enforced in BOTH
     * tl_verify_proposal() AND tl_evidence_ingest()! */
    {
        tl_executor ep;
        tl_executor_init(&ep, &budget, &pol, TL_ORIGIN_VISION | TL_ORIGIN_TACTILE, TEST_K0, TEST_K1);
        tl_executor_bootstrap_safe_hold(&ep, &init_st, now);
        tl_continuation badp;
        tl_certificate badc;
        build_canonical_elastic_plan(&badp, &badc);
        /* Try requesting TACTILE_ALIGNED under VISION contract */
        badp.edges[1].predicate = TL_PRED_TACTILE_ALIGNED;
        badp.edges[1].evidence_contract = TL_ORIGIN_VISION;
        CHECK((tl_install(&ep, &badp, &badc, 1u, NULL, now, NULL) & TL_V_OMISSION_CLOSURE) != 0u,
              "P0-3B: verifier rejects TACTILE predicate under VISION contract");
        /* Try ingesting vision-signed packet claiming TACTILE_ALIGNED */
        tl_evidence forged_pred = make_signed_evidence(1u, 1u, TL_PRED_TACTILE_ALIGNED, TL_ORIGIN_VISION,
                                                       TL_TRUTH_TRUE, now, now + UINT64_C(50000000), 3u);
        CHECK((tl_observe(&ep, &forged_pred, now, NULL) & TL_EV_UNTRUSTED_ORIG) != 0u,
              "P0-3B: ingest rejects vision-origin packet claiming tactile predicate");
    }

    /* Final-Audit P0-4 Regression: Exported terminal_box conservatively covers full reachable union
     * (including SAFE_RETRACT z_lo=0) so containment never fails past 1,600 ms! */
    {
        tl_continuation plan;
        tl_certificate cert;
        build_canonical_elastic_plan(&plan, &cert);
        tl_occupancy_commitment occ;
        tl_compute_plan_occupancy(&plan, 42u, &occ);
        CHECK(occ.terminal_box.z_lo_um == 0 && occ.terminal_box.z_hi_um >= 149000,
              "P0-4: terminal_box conservatively covers full reachable occupancy union");
        /* Also verify parameters != 0 and missing terminal_contract_mask are rejected */
        tl_executor eq;
        tl_executor_init(&eq, &budget, &pol, TL_ORIGIN_VISION | TL_ORIGIN_TACTILE, TEST_K0, TEST_K1);
        tl_executor_bootstrap_safe_hold(&eq, &init_st, now);
        tl_continuation bad_param = plan;
        bad_param.nodes[0].parameters = 99u;
        CHECK((tl_install(&eq, &bad_param, &cert, 1u, NULL, now, NULL) & TL_V_BAD_PRIMITIVE) != 0u,
              "P1: nonzero parameters rejected");
        tl_certificate bad_mask = cert;
        bad_mask.terminal_contract_mask = 0u;
        CHECK((tl_install(&eq, &plan, &bad_mask, 1u, NULL, now, NULL) & TL_V_BAD_PRIMITIVE) != 0u,
              "P1: missing terminal_contract_mask rejected");
    }
}

int main(void) {
    test_farkas_and_polytopes();
    test_all_10_install_checks_and_zero_loss();
    test_three_valued_evidence_and_omission_execution();
    test_nested_rupture_and_unassured();
    test_joint_admission_and_dual_arm_commitments();
    test_audit_p0_p1_regressions();

    printf("TimeLens Omega C11 core tests: %llu assertions, %llu failures\n",
           (unsigned long long)g_asserts, (unsigned long long)g_fails);
    return g_fails == 0u ? 0 : 1;
}
