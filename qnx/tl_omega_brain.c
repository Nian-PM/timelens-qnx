/* TimeLens Omega — Untrusted Async Upstream Brain / VLA Policy Proposer (QNX 8.0).
 *
 * Runs as an untrusted lower-priority process (`SCHED_FIFO` 35) proposing
 * certified continuations via `DCMD_TL_OMEGA_INSTALL`.
 * - Demonstrates rejection of invalid/adversarial proposals with ZERO option loss.
 * - Uses `tl_joint_admit()` ("When Motion Moves Deadlines") to select the right
 *   prefix (FAST / ELASTIC / CAUTIOUS+PROBE) under current vision delay.
 * - Loops asynchronously after install so in Act 4 ("Kill the Brain") and M5
 *   (Dual-Arm Simultaneous Kill), the director sends a REAL `SIGKILL` (`kill -9`)
 *   while this process is actively running!
 */

#if !defined(__QNXNTO__)
#error "Build tl_omega_brain.c with QNX SDP 8.0 qcc."
#endif

#include "tl_omega_abi.h"
#include <devctl.h>
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static volatile sig_atomic_t g_stop = 0;
static void on_sig(int s) { (void)s; g_stop = 1; }

static void build_continuation(uint16_t start_prim,
                               uint16_t obligation_set_id,
                               uint32_t commitment_id,
                               int32_t arm_x_offset_um,
                               int with_commitment,
                               tl_continuation *plan,
                               tl_certificate *cert) {
    memset(plan, 0, sizeof(*plan));
    memset(cert, 0, sizeof(*cert));

    uint16_t dur = (start_prim == TL_PRIM_APPROACH_FAST) ? 20u
                 : (start_prim == TL_PRIM_APPROACH_ELASTIC ? 35u : 50u);

    plan->node_count = 10u;
    plan->root_node = 0u;
    plan->obligation_set_id = obligation_set_id;

    plan->nodes[0] = (tl_node){ start_prim,              0, dur, 0, (start_prim == TL_PRIM_APPROACH_FAST ? 3u : 4u), 7, 5, 0, 0 };
    uint16_t e_n1 = (start_prim == TL_PRIM_APPROACH_FAST) ? 3u : 4u;
    plan->nodes[1] = (tl_node){ TL_PRIM_TACTILE_PROBE,   0, 65, e_n1, 3, 8, 5, 0, 0 };
    uint16_t e_n3 = (uint16_t)(e_n1 + 3u);
    plan->nodes[2] = (tl_node){ TL_PRIM_INSERT_CENTER,   0, 60, e_n3, 0, 6, 5, 0, 0 };
    /* N3 (ALIGN_SHIFT) already required positive DISPLACED clearance to enter; once lateral shift
     * completes (18 ticks), timeout transitions directly to N4 (INSERT_SHIFTED) with live entry gate! */
    plan->nodes[3] = (tl_node){ TL_PRIM_ALIGN_SHIFT,     0, 18, e_n3, 2, 4, 5, 0, 0 };
    uint16_t e_end = (uint16_t)(e_n3 + 2u);
    plan->nodes[4] = (tl_node){ TL_PRIM_INSERT_SHIFTED,  0, 75, e_end, 0, 6, 5, 0, 0 };
    plan->nodes[5] = (tl_node){ TL_PRIM_RUPTURE_RECOVER, 0, 25, e_end, 0, 8, 8, 0, 0 };
    plan->nodes[6] = (tl_node){ TL_PRIM_SEATED_HOLD,     0, 100, e_end, 0, 6, 6, 1, 0 };
    plan->nodes[7] = (tl_node){ TL_PRIM_DECEL_BRAKE,     0, 20, e_end, 0, 8, 5, 0, 0 };
    plan->nodes[8] = (tl_node){ TL_PRIM_SAFE_RETRACT,    0, 55, e_end, 0, 9, 5, 0, 0 };
    plan->nodes[9] = (tl_node){ TL_PRIM_SAFE_HOLD,       0, 100, e_end, 0, 9, 9, 1, 0 };

    uint16_t e_early = (start_prim == TL_PRIM_APPROACH_FAST) ? 14u
                     : (start_prim == TL_PRIM_APPROACH_ELASTIC ? 24u : 38u);
    uint16_t idx = 0u;
    plan->edges[idx++] = (tl_edge){ TL_PRED_MODE_OBSTRUCTED,  7, TL_ORIGIN_VISION, 2, (uint16_t)(dur - 1u), 0, TL_TRUTH_TRUE, 0 };
    plan->edges[idx++] = (tl_edge){ TL_PRED_MODE_ALIGNED,     2, TL_ORIGIN_VISION, e_early, (uint16_t)(dur - 1u), 1, TL_TRUTH_TRUE, 0 };
    plan->edges[idx++] = (tl_edge){ TL_PRED_MODE_DISPLACED,   3, TL_ORIGIN_VISION, e_early, (uint16_t)(dur - 1u), 2, TL_TRUTH_TRUE, 0 };
    if (start_prim != TL_PRIM_APPROACH_FAST) {
        /* Uses Z3 non-diagonal Farkas witness when start_prim == TL_PRIM_APPROACH_ELASTIC! */
        plan->edges[idx++] = (tl_edge){ TL_PRED_VISION_AVAILABLE, 1, TL_ORIGIN_TACTILE, e_early, (uint16_t)(dur - 1u), 3, TL_TRUTH_FALSE, 0 };
    }
    plan->edges[idx++] = (tl_edge){ TL_PRED_TACTILE_OBSTRUCTED, 8, TL_ORIGIN_TACTILE, 10, 62, 0, TL_TRUTH_TRUE, 0 };
    plan->edges[idx++] = (tl_edge){ TL_PRED_TACTILE_ALIGNED,    2, TL_ORIGIN_TACTILE, 20, 62, 1, TL_TRUTH_TRUE, 0 };
    plan->edges[idx++] = (tl_edge){ TL_PRED_TACTILE_DISPLACED,  3, TL_ORIGIN_TACTILE, 20, 62, 2, TL_TRUTH_TRUE, 0 };
    plan->edges[idx++] = (tl_edge){ TL_PRED_MODE_DISPLACED,     4, TL_ORIGIN_VISION,  15, 18, 0, TL_TRUTH_TRUE, 0 };
    plan->edges[idx++] = (tl_edge){ TL_PRED_TACTILE_DISPLACED,  4, TL_ORIGIN_TACTILE, 15, 18, 1, TL_TRUTH_TRUE, 0 };
    plan->edge_count = idx;

    cert->library_version = TL_OMEGA_LIBRARY_VERSION;
    cert->model_version = TL_OMEGA_MODEL_VERSION;
    cert->entry_contract_prim = start_prim;
    cert->terminal_contract_mask = (uint16_t)((1u << TL_PRIM_SAFE_HOLD) | (1u << TL_PRIM_SEATED_HOLD));
    cert->occupancy_commitment_id = commitment_id;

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

    if (with_commitment) {
        tl_compute_plan_occupancy(plan, commitment_id, &cert->exported_occupancy);
        /* Note: exported occupancy inside actuator_rm is in local arm coordinates;
         * arm_x_offset_um shifts global frame for inter-arm disjointness verification. */
        (void)arm_x_offset_um;
    }
}

int main(int argc, char **argv) {
    const char *dev_path = TL_OMEGA_DEFAULT_PATH;
    uint32_t vision_rt_ms = 14u;
    uint32_t tactile_rt_ms = 35u;
    uint8_t vision_avail = 1u;
    uint8_t allow_elastic = 1u;
    uint8_t allow_probe = 1u;
    int test_adversarial = 0;
    int test_encroach = 0;
    int with_commitment = 0;
    uint32_t commitment_id = 0u;
    int stay_alive_ms = 0;

    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--path") == 0 && i + 1 < argc) dev_path = argv[++i];
        else if (strcmp(argv[i], "--vision-rt-ms") == 0 && i + 1 < argc) vision_rt_ms = (uint32_t)atoi(argv[++i]);
        else if (strcmp(argv[i], "--tactile-rt-ms") == 0 && i + 1 < argc) tactile_rt_ms = (uint32_t)atoi(argv[++i]);
        else if (strcmp(argv[i], "--vision-avail") == 0 && i + 1 < argc) vision_avail = (uint8_t)atoi(argv[++i]);
        else if (strcmp(argv[i], "--allow-elastic") == 0 && i + 1 < argc) allow_elastic = (uint8_t)atoi(argv[++i]);
        else if (strcmp(argv[i], "--allow-probe") == 0 && i + 1 < argc) allow_probe = (uint8_t)atoi(argv[++i]);
        else if (strcmp(argv[i], "--adversarial") == 0) test_adversarial = 1;
        else if (strcmp(argv[i], "--test-encroach") == 0) test_encroach = 1;
        else if (strcmp(argv[i], "--commitment-id") == 0 && i + 1 < argc) {
            with_commitment = 1;
            commitment_id = (uint32_t)atoi(argv[++i]);
        }
        else if (strcmp(argv[i], "--stay-alive-ms") == 0 && i + 1 < argc) stay_alive_ms = atoi(argv[++i]);
    }

    signal(SIGTERM, on_sig);
    signal(SIGINT, on_sig);

    int fd = open(dev_path, O_RDWR);
    if (fd < 0) {
        perror("brain open");
        return 1;
    }

    tl_omega_inspect_msg insp;
    memset(&insp, 0, sizeof(insp));
    if (devctl(fd, DCMD_TL_OMEGA_INSPECT, &insp, sizeof(insp), NULL) != EOK) {
        perror("brain inspect");
        close(fd);
        return 1;
    }

    tl_admission_request areq = {
        vision_rt_ms, tactile_rt_ms, vision_avail, 1u, allow_elastic, allow_probe
    };
    tl_admission_result ares = tl_joint_admit(&areq);
    /* P1 #10: Admission refusal is UNCONDITIONAL — no runtime flag may bypass refusal! */
    if (!ares.admitted) {
        printf("{\"role\":\"brain\",\"path\":\"%s\",\"pid\":%d,\"admitted\":0,"
               "\"install_skipped_unadmitted\":1,\"installed_gen\":%" PRIu64 "}\n",
               dev_path, (int)getpid(), insp.status.generation);
        fflush(stdout);
        close(fd);
        return 0;
    }
    uint16_t start_prim = ares.selected_prim_id;
    if (start_prim == TL_PRIM_TACTILE_PROBE) {
        start_prim = TL_PRIM_APPROACH_ELASTIC; /* Approach enters tactile probe via Farkas edge */
    }

    tl_omega_install_msg imsg;
    memset(&imsg, 0, sizeof(imsg));
    imsg.expected_gen = insp.status.generation;
    build_continuation(start_prim, 1u, commitment_id, 0, with_commitment, &imsg.proposal, &imsg.cert);

    /* Optional adversarial rejection test before valid install */
    uint32_t adv_reasons = 0u;
    if (test_adversarial) {
        tl_omega_install_msg bad = imsg;
        /* Break omission closure + forge diagonal proof on Farkas edge */
        bad.proposal.nodes[7].timeout_next = 7u;
        if (start_prim == TL_PRIM_APPROACH_ELASTIC) {
            bad.cert.transition_proof[3] = TL_PROOF_DIRECT_DIAG;
        }
        if (devctl(fd, DCMD_TL_OMEGA_INSTALL, &bad, sizeof(bad), NULL) == EOK) {
            adv_reasons = bad.reasons;
        }
    }

    /* Optional non-monotonic occupancy expansion test (Dual-Arm M5) */
    uint32_t encroach_reasons = 0u;
    if (test_encroach && with_commitment) {
        tl_omega_install_msg enc = imsg;
        enc.cert.exported_occupancy.buckets[0].x_hi_um += 50000; /* Encroaches +50mm into neighbor arm! */
        if (devctl(fd, DCMD_TL_OMEGA_INSTALL, &enc, sizeof(enc), NULL) == EOK) {
            encroach_reasons = enc.reasons;
        }
    }

    /* Submit valid proof-carrying continuation */
    if (devctl(fd, DCMD_TL_OMEGA_INSTALL, &imsg, sizeof(imsg), NULL) != EOK) {
        perror("brain install");
        close(fd);
        return 1;
    }

    printf("{\"role\":\"brain\",\"path\":\"%s\",\"pid\":%d,\"admitted\":%u,"
           "\"used_probe\":%u,\"deadline_ms\":%u,\"slack_ms\":%d,"
           "\"start_prim\":%u,\"install_accepted\":%u,\"install_reasons\":%u,\"installed_gen\":%" PRIu64 ","
           "\"verify_cycles\":%" PRIu64 ",\"adv_rejected_reasons\":%u,\"encroach_rejected_reasons\":%u}\n",
           dev_path, (int)getpid(), ares.admitted, ares.used_tactile_probe,
           ares.effective_deadline_ms, ares.slack_ms, start_prim,
           imsg.accepted, imsg.reasons, imsg.installed_gen, imsg.verify_cycles,
           adv_reasons, encroach_reasons);
    fflush(stdout);

    /* Keep alive asynchronously so Act 4 / M5 can deliver real SIGKILL mid-maneuver! */
    int waited = 0;
    while (!g_stop && waited < stay_alive_ms) {
        struct timespec ts = { 0, 20000000L }; /* 20 ms */
        nanosleep(&ts, NULL);
        waited += 20;
        /* Periodically inspect like a live async VLA planner waiting for next replan */
        (void)devctl(fd, DCMD_TL_OMEGA_INSPECT, &insp, sizeof(insp), NULL);
    }

    close(fd);
    return 0;
}
