/* TimeLens Omega — Untrusted Upstream Vision Process (QNX 8.0).
 *
 * Samples camera view of fixture, incurs realistic compute latency (`--delay-ms`),
 * wraps observations in TimeLens v1 `tl_token` + SipHash-2-4 `tl_evidence`, and
 * publishes via `DCMD_TL_OMEGA_OBSERVE`.
 *
 * Fault modes:
 *   - `--delay-ms 48`   : Act 2 compute delay (18 ms fast deadline misses; 55 ms elastic passes!)
 *   - `--inject-stale`  : Republishes stale frame with old obs_min_ns (v1 token blocks -> UNKNOWN)
 *   - `--inject-calib`  : Calibration epoch v19 != v3 split-brain (v1 token blocks -> UNKNOWN)
 *   - `--withdraw`      : Act 3 vision guarantee withdrawn (process emits nothing)
 *   - Real `SIGKILL`    : Act 4 killed mid-maneuver by director!
 */

#if !defined(__QNXNTO__)
#error "Build tl_omega_vision.c with QNX SDP 8.0 qcc."
#endif

#define TL_OMEGA_VISION_PRODUCER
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

int main(int argc, char **argv) {
    const char *dev_path = TL_OMEGA_DEFAULT_PATH;
    int delay_ms = 14;
    int start_after_ms = 30;
    int duration_ms = 800;
    int withdraw = 0;
    int inject_stale = 0;
    int inject_calib = 0;

    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--path") == 0 && i + 1 < argc) dev_path = argv[++i];
        else if (strcmp(argv[i], "--delay-ms") == 0 && i + 1 < argc) delay_ms = atoi(argv[++i]);
        else if (strcmp(argv[i], "--start-after-ms") == 0 && i + 1 < argc) start_after_ms = atoi(argv[++i]);
        else if (strcmp(argv[i], "--duration-ms") == 0 && i + 1 < argc) duration_ms = atoi(argv[++i]);
        else if (strcmp(argv[i], "--withdraw") == 0) withdraw = 1;
        else if (strcmp(argv[i], "--inject-stale") == 0) inject_stale = 1;
        else if (strcmp(argv[i], "--inject-calib") == 0) inject_calib = 1;
    }

    signal(SIGTERM, on_sig);
    signal(SIGINT, on_sig);

    int fd = open(dev_path, O_RDWR);
    if (fd < 0) {
        perror("vision open");
        return 1;
    }

    sleep_ms(start_after_ms);
    uint64_t t0 = mono_ns();
    uint64_t seq = 1u;
    uint32_t sent = 0u, accepted = 0u, rejected = 0u;
    uint64_t sum_eval_cycles = 0u;

    while (!g_stop) {
        uint64_t elapsed_ms = (mono_ns() - t0) / 1000000ULL;
        if ((int)elapsed_ms >= duration_ms) break;

        if (withdraw) {
            sleep_ms(30);
            continue;
        }

        tl_omega_sensor_snap_msg snap;
        memset(&snap, 0, sizeof(snap));
        if (devctl(fd, DCMD_TL_OMEGA_SENSOR_SNAP, &snap, sizeof(snap), NULL) != EOK) {
            sleep_ms(20);
            continue;
        }
        uint64_t capture_ns = snap.capture_ns;

        /* Real vision inference latency */
        sleep_ms(delay_ms);
        if (g_stop) break;

        uint64_t now = mono_ns();
        uint32_t pred = snap.vision_slot_occluded ? TL_PRED_MODE_OBSTRUCTED
                      : ((snap.vision_slot_y_um > 6000 || snap.vision_slot_y_um < -6000)
                         ? TL_PRED_MODE_DISPLACED : TL_PRED_MODE_ALIGNED);

        tl_omega_observe_msg omsg;
        memset(&omsg, 0, sizeof(omsg));
        omsg.evidence.generation = snap.active_generation;
        omsg.evidence.sequence = seq++;
        omsg.evidence.payload_digest = UINT64_C(0x1122334455667788) ^ pred ^ (seq << 8);
        omsg.evidence.valid_until_ns = now + UINT64_C(120000000);
        omsg.evidence.predicate = pred;
        omsg.evidence.provenance_contract = TL_ORIGIN_VISION;
        omsg.evidence.trusted_origin = TL_ORIGIN_VISION;
        omsg.evidence.truth_value = TL_TRUTH_TRUE;

        uint64_t tok_cap = inject_stale ? (capture_ns > UINT64_C(300000000) ? capture_ns - UINT64_C(300000000) : 1u)
                                        : capture_ns;
        uint32_t calib = inject_calib ? 19u : 3u;
        tl_leaf(&omsg.evidence.provenance, tok_cap, calib, 1u, 1u, 1u, UINT64_C(1));
        omsg.evidence.integrity_tag = tl_evidence_compute_tag_subkey(
            &omsg.evidence, TL_OMEGA_VIS_SUBKEY0, TL_OMEGA_VIS_SUBKEY1
        );

        if (devctl(fd, DCMD_TL_OMEGA_OBSERVE, &omsg, sizeof(omsg), NULL) == EOK) {
            sent++;
            sum_eval_cycles += omsg.eval_cycles;
            if (omsg.reasons == TL_EV_OK) accepted++;
            else rejected++;
        }
        sleep_ms(30);
    }

    printf("{\"role\":\"vision\",\"path\":\"%s\",\"pid\":%d,\"delay_ms\":%d,"
           "\"withdraw\":%d,\"sent\":%u,\"accepted\":%u,\"rejected\":%u,\"avg_eval_cycles\":%" PRIu64 "}\n",
           dev_path, (int)getpid(), delay_ms, withdraw, sent, accepted, rejected,
           sent ? (uint64_t)(sum_eval_cycles / sent) : UINT64_C(0));
    fflush(stdout);
    close(fd);
    return 0;
}
