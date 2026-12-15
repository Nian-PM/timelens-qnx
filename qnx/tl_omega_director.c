/* TimeLens Omega — QNX 8.0 Five-Act "Kill the Brain" & Dual-Arm Helper CLI.
 *
 * Lightweight QNX target control utility invoked by `run_omega_qnx_suite.sh`:
 *   - `--reset <path> --act N --mode M [--arm-offset UM] [--commit-id ID]`
 *   - `--inject <path> --dist <1=guarded|2=severe|3=slip> [--dy UM] [--dfz MN]`
 *   - `--inspect <path> [--label TAG]`
 *   - `--wait-terminal <path> --timeout-ms MS [--label TAG]`
 */

#if !defined(__QNXNTO__)
#error "Build tl_omega_director.c with QNX SDP 8.0 qcc."
#endif

#include "tl_omega_abi.h"
#include <devctl.h>
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static void sleep_ms(int ms) {
    struct timespec ts;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (long)(ms % 1000) * 1000000L;
    nanosleep(&ts, NULL);
}

static void print_inspect_json(const char *label, const char *path, const tl_omega_inspect_msg *m) {
    const tl_primitive_contract *pc = tl_get_primitive(m->status.active_primitive);
    printf("{\"label\":\"%s\",\"path\":\"%s\",\"act\":%u,\"gen\":%" PRIu64
           ",\"ticks\":%" PRIu64 ",\"elapsed_ms\":%" PRIu64
           ",\"active_node\":%u,\"active_prim\":%u,\"prim_name\":\"%s\""
           ",\"assurance\":%u,\"in_terminal\":%u,\"task_completed\":%u"
           ",\"safety_violations\":%u,\"accepted_installs\":%u,\"rejected_installs\":%u"
           ",\"rejected_evidence\":%u,\"local_autonomy_ms\":%" PRIu64
           ",\"z_mm\":%.3f,\"y_mm\":%.3f,\"fz_N\":%.3f,\"peak_fz_N\":%.3f,\"cycles_per_sec\":%" PRIu64
           ",\"occ_x_lo_mm\":%.2f,\"occ_x_hi_mm\":%.2f,\"commit_x_lo_mm\":%.2f,\"commit_x_hi_mm\":%.2f}\n",
           label, path, m->act_id, m->status.generation,
           m->tick_count, m->elapsed_ms,
           m->status.active_node, m->status.active_primitive, pc ? pc->name : "NONE",
           m->status.assurance_mode, m->status.in_invariant_terminal, m->task_completed,
           m->safety_violations, m->accepted_installs, m->rejected_installs,
           m->rejected_evidence, (uint64_t)(m->status.local_autonomy_ns / UINT64_C(1000000)),
           (double)m->state.x[0] / 1000.0, (double)m->state.x[2] / 1000.0,
           (double)m->state.x[3] / 1000.0, (double)m->peak_fz_mN / 1000.0,
           m->cycles_per_sec,
           (double)m->current_occ_box.x_lo_um / 1000.0, (double)m->current_occ_box.x_hi_um / 1000.0,
           (double)m->committed_occ_box.x_lo_um / 1000.0, (double)m->committed_occ_box.x_hi_um / 1000.0);
    fflush(stdout);
}

int main(int argc, char **argv) {
    const char *mode_cmd = NULL;
    const char *dev_path = TL_OMEGA_DEFAULT_PATH;
    const char *label = "inspect";
    uint32_t act_id = 1u;
    uint32_t true_mode = 0u;
    uint32_t seed = 42u;
    int32_t arm_offset = 0;
    uint32_t commit_id = 0u;
    uint32_t dist_kind = 0u;
    int32_t dy = 0, dfz = 0;
    int timeout_ms = 2200;

    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--reset") == 0) mode_cmd = "reset";
        else if (strcmp(argv[i], "--inject") == 0) mode_cmd = "inject";
        else if (strcmp(argv[i], "--inspect") == 0) mode_cmd = "inspect";
        else if (strcmp(argv[i], "--wait-terminal") == 0) mode_cmd = "wait";
        else if (strcmp(argv[i], "--path") == 0 && i + 1 < argc) dev_path = argv[++i];
        else if (strcmp(argv[i], "--label") == 0 && i + 1 < argc) label = argv[++i];
        else if (strcmp(argv[i], "--act") == 0 && i + 1 < argc) act_id = (uint32_t)atoi(argv[++i]);
        else if (strcmp(argv[i], "--mode") == 0 && i + 1 < argc) true_mode = (uint32_t)atoi(argv[++i]);
        else if (strcmp(argv[i], "--seed") == 0 && i + 1 < argc) seed = (uint32_t)atoi(argv[++i]);
        else if (strcmp(argv[i], "--arm-offset") == 0 && i + 1 < argc) arm_offset = (int32_t)atoi(argv[++i]);
        else if (strcmp(argv[i], "--commit-id") == 0 && i + 1 < argc) commit_id = (uint32_t)atoi(argv[++i]);
        else if (strcmp(argv[i], "--dist") == 0 && i + 1 < argc) dist_kind = (uint32_t)atoi(argv[++i]);
        else if (strcmp(argv[i], "--dy") == 0 && i + 1 < argc) dy = (int32_t)atoi(argv[++i]);
        else if (strcmp(argv[i], "--dfz") == 0 && i + 1 < argc) dfz = (int32_t)atoi(argv[++i]);
        else if (strcmp(argv[i], "--timeout-ms") == 0 && i + 1 < argc) timeout_ms = atoi(argv[++i]);
    }

    if (!mode_cmd) {
        fprintf(stderr, "Usage: tl_omega_director --reset|--inject|--inspect|--wait-terminal ...\n");
        return 1;
    }

    int fd = open(dev_path, O_RDWR);
    if (fd < 0) {
        perror("director open");
        return 1;
    }

    if (strcmp(mode_cmd, "reset") == 0) {
        tl_omega_reset_msg r;
        memset(&r, 0, sizeof(r));
        r.act_id = act_id;
        r.true_mode = true_mode;
        r.seed = seed;
        r.arm_x_offset_um = arm_offset;
        if (commit_id > 0u) {
            r.initial_commitment.commitment_id = commit_id;
            r.initial_commitment.active = 1u;
            /* Conservative local arm envelope [-35mm, +40mm] x [0, 150mm];
             * Arm A offset=0 -> global [-35, +40] mm; Arm B offset=+100mm -> global [+65, +140] mm -> 25 mm strict gap! */
            for (uint32_t b = 0; b < TL_OCC_BUCKETS; ++b) {
                r.initial_commitment.buckets[b] = (tl_occ_box){ -35000, 40000, 0, 150000 };
            }
            r.initial_commitment.terminal_box = (tl_occ_box){ -35000, 40000, 0, 150000 };
        }
        if (devctl(fd, DCMD_TL_OMEGA_RESET, &r, sizeof(r), NULL) != EOK) {
            perror("director reset");
            close(fd);
            return 1;
        }
    } else if (strcmp(mode_cmd, "inject") == 0) {
        tl_omega_dist_msg d = { dist_kind, dy, dfz, 0u };
        if (devctl(fd, DCMD_TL_OMEGA_INJECT_DIST, &d, sizeof(d), NULL) != EOK) {
            perror("director inject");
            close(fd);
            return 1;
        }
    } else if (strcmp(mode_cmd, "inspect") == 0) {
        tl_omega_inspect_msg m;
        memset(&m, 0, sizeof(m));
        if (devctl(fd, DCMD_TL_OMEGA_INSPECT, &m, sizeof(m), NULL) != EOK) {
            perror("director inspect");
            close(fd);
            return 1;
        }
        print_inspect_json(label, dev_path, &m);
    } else if (strcmp(mode_cmd, "wait") == 0) {
        int waited = 0;
        tl_omega_inspect_msg m;
        memset(&m, 0, sizeof(m));
        while (waited < timeout_ms) {
            if (devctl(fd, DCMD_TL_OMEGA_INSPECT, &m, sizeof(m), NULL) == EOK) {
                if (m.status.generation >= 2u &&
                    (m.status.in_invariant_terminal || m.status.assurance_mode == TL_ASSURANCE_UNASSURED)) {
                    break;
                }
            }
            sleep_ms(30);
            waited += 30;
        }
        /* Wait 100 ms extra to verify stability in terminal hold */
        sleep_ms(100);
        (void)devctl(fd, DCMD_TL_OMEGA_INSPECT, &m, sizeof(m), NULL);
        print_inspect_json(label, dev_path, &m);
    }

    close(fd);
    return 0;
}
