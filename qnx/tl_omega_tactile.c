/* TimeLens Omega — Trusted Local Tactile Compliance Sensor Process (QNX 8.0).
 *
 * Runs locally (`SCHED_FIFO` prio 55) as part of the trusted local dependency set
 * D_local. Stays alive even when upstream brain/VLA/vision are withdrawn (Act 3)
 * or `SIGKILL`'d (Act 4)!
 *
 * When `--declare-vision-offline` is set (Act 3 / Act 4 post-kill local monitor),
 * publishes authenticated `TL_PRED_VISION_AVAILABLE = TL_TRUTH_FALSE`, triggering
 * the Z3/Farkas-certified `PRIM_APPROACH_ELASTIC -> PRIM_TACTILE_PROBE` edge.
 * Once in `PRIM_TACTILE_PROBE`, locally senses compliance touch and publishes
 * `TL_PRED_TACTILE_{ALIGNED|DISPLACED|OBSTRUCTED} = TL_TRUTH_TRUE` with ZERO vision!
 */

#if !defined(__QNXNTO__)
#error "Build tl_omega_tactile.c with QNX SDP 8.0 qcc."
#endif

#define TL_OMEGA_TACTILE_PRODUCER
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

static uint64_t mono_ns(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * UINT64_C(1000000000) + (uint64_t)t.tv_nsec;
}

static void sleep_ms(int ms) {
    if (ms <= 0) return;
    struct timespec ts;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (long)(ms % 1000) * 1000000L;
    nanosleep(&ts, NULL);
}

static int send_tactile_ev(int fd, uint64_t gen, uint64_t *seq, uint32_t pred, uint32_t truth, uint64_t cap_ns) {
    tl_omega_observe_msg omsg;
    memset(&omsg, 0, sizeof(omsg));
    uint64_t now = mono_ns();
    omsg.evidence.generation = gen;
    omsg.evidence.sequence = (*seq)++;
    omsg.evidence.payload_digest = UINT64_C(0x9988776655443322) ^ pred ^ (*seq << 8);
    omsg.evidence.valid_until_ns = now + UINT64_C(120000000); /* <= 150 ms token policy age */
    omsg.evidence.predicate = pred;
    omsg.evidence.provenance_contract = TL_ORIGIN_TACTILE;
    omsg.evidence.trusted_origin = TL_ORIGIN_TACTILE;
    omsg.evidence.truth_value = truth;
    tl_leaf(&omsg.evidence.provenance, cap_ns, 3u, 1u, 1u, 1u, UINT64_C(1));
    omsg.evidence.integrity_tag = tl_evidence_compute_tag_subkey(
        &omsg.evidence, TL_OMEGA_TAC_SUBKEY0, TL_OMEGA_TAC_SUBKEY1
    );
    if (devctl(fd, DCMD_TL_OMEGA_OBSERVE, &omsg, sizeof(omsg), NULL) == EOK && omsg.reasons == TL_EV_OK) {
        return 1;
    }
    return 0;
}

int main(int argc, char **argv) {
    const char *dev_path = TL_OMEGA_DEFAULT_PATH;
    int duration_ms = 1800;
    int vision_timeout_ms = -1; /* >=0 enables automatic live CLOCK_MONOTONIC vision-silence detection! */

    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--path") == 0 && i + 1 < argc) dev_path = argv[++i];
        else if (strcmp(argv[i], "--duration-ms") == 0 && i + 1 < argc) duration_ms = atoi(argv[++i]);
        else if ((strcmp(argv[i], "--vision-timeout-ms") == 0 ||
                  strcmp(argv[i], "--vision-offline-at-ms") == 0) && i + 1 < argc) {
            vision_timeout_ms = atoi(argv[++i]);
        }
    }

    signal(SIGTERM, on_sig);
    signal(SIGINT, on_sig);

    int fd = open(dev_path, O_RDWR);
    if (fd < 0) {
        perror("tactile open");
        return 1;
    }

    uint64_t t0 = mono_ns();
    uint64_t seq = 1u;
    uint32_t probe_resolutions = 0u;
    int sent_vis_false = 0;

    while (!g_stop) {
        uint64_t elapsed_ms = (mono_ns() - t0) / 1000000ULL;
        if ((int)elapsed_ms >= duration_ms) break;

        tl_omega_sensor_snap_msg snap;
        memset(&snap, 0, sizeof(snap));
        if (devctl(fd, DCMD_TL_OMEGA_SENSOR_SNAP, &snap, sizeof(snap), NULL) == EOK) {
            if (snap.active_generation >= 2u) {
                /* Genuine local liveness detection: emit VISION_AVAILABLE=FALSE ONLY when
                 * live CLOCK_MONOTONIC vision silence inside actuator_rm exceeds vision_timeout_ms! */
                if (vision_timeout_ms >= 0 && (int)snap.vision_silence_ms >= vision_timeout_ms &&
                    snap.active_primitive <= TL_PRIM_APPROACH_CAUTIOUS) {
                    if (send_tactile_ev(fd, snap.active_generation, &seq,
                                        TL_PRED_VISION_AVAILABLE, TL_TRUTH_FALSE, snap.capture_ns)) {
                        sent_vis_false = 1;
                    }
                }
                if (snap.active_primitive == TL_PRIM_TACTILE_PROBE) {
                    /* P0 #4: Classify fixture mode SOLELY from modeled physical tactile
                     * measurements (z_um, fz_tactile_mN, fy_tactile_mN).
                     * Free air (z > 34 mm) is indistinguishable -> emit NOTHING (UNKNOWN)! */
                    int pred = -1;
                    int64_t abs_fy = snap.fy_tactile_mN < 0 ? -snap.fy_tactile_mN : snap.fy_tactile_mN;
                    if (snap.z_um <= 34500) {
                        if (snap.fz_tactile_mN >= 14500 && abs_fy <= 500) {
                            pred = TL_PRED_TACTILE_OBSTRUCTED;
                        } else if (snap.fz_tactile_mN >= 12200 && abs_fy >= 2200) {
                            pred = TL_PRED_TACTILE_DISPLACED;
                        } else if (snap.z_um <= 31500 && snap.fz_tactile_mN >= 10500 &&
                                   snap.fz_tactile_mN <= 11800 && abs_fy <= 800) {
                            pred = TL_PRED_TACTILE_ALIGNED;
                        }
                    }
                    if (pred >= 0) {
                        if (send_tactile_ev(fd, snap.active_generation, &seq,
                                            (uint32_t)pred, TL_TRUTH_TRUE, snap.capture_ns)) {
                            probe_resolutions++;
                        }
                    }
                }
            }
        }
        sleep_ms(20);
    }

    printf("{\"role\":\"tactile\",\"path\":\"%s\",\"pid\":%d,\"sent_vis_false\":%d,\"probe_resolutions\":%u}\n",
           dev_path, (int)getpid(), sent_vis_false, probe_resolutions);
    fflush(stdout);
    close(fd);
    return 0;
}
