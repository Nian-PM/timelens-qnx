/* QNX 8.0 Multi-Process Closed-Loop Real-Time Pipeline.
 *
 * Roles (each launched as a separate QNX process with SCHED_FIFO priority):
 *   --role relay      (Prio 40) : name_attach(timelens-relay-v1), 3-IOV MsgReceivev/MsgReply,
 *                                 Priority Inheritance when Prio-50 controller pulls frames.
 *   --role posepub    (Prio 55) : 100 Hz camera pose publisher -> /dev/timelens/pose devctl.
 *   --role vision     (Prio 35) : 30 Hz camera sampler + 2-worker 55 ms perception pipeline ->
 *                                 MsgSendv 3-IOV to relay, measures actual QNX response times.
 *   --role controller (Prio 50) : 50 Hz closed-loop tracker -> MsgSendv to relay + devctl to
 *                                 /dev/timelens/pose + devctl Tier-1 to /dev/timelens/actuator.
 *   --role exporter   (Prio 10) : Wait-free SPSC SHM ring consumer -> JSONL evidence log.
 */
#if !defined(__QNXNTO__)
#error "Build tl_pipeline.c with QNX SDP 8.0 qcc."
#endif

#include "tl_qnx_system.h"
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <math.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/dispatch.h>
#include <sys/iomsg.h>
#include <sys/mman.h>
#include <sys/neutrino.h>
#include <sys/procmgr.h>
#include <sys/syspage.h>
#include <sys/trace.h>
#include <time.h>
#include <unistd.h>

_Static_assert(sizeof(tl_relay_hdr) >= sizeof(struct _pulse),
               "first MsgReceivev IOV must hold a complete QNX 8 pulse");
_Static_assert(TL_RELAY_MSG_PUSH > _IO_MAX, "relay msg overlaps _IO_MAX");

static volatile sig_atomic_t g_stop = 0;

static void on_signal(int sig) {
    (void)sig;
    g_stop = 1;
}

static uint64_t mono_ns(void) {
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC, &t) == -1) {
        perror("clock_gettime");
        exit(EXIT_FAILURE);
    }
    return (uint64_t)t.tv_sec * UINT64_C(1000000000) + (uint64_t)t.tv_nsec;
}

static void sleep_abs_ns(uint64_t target_ns) {
    struct timespec ts = {
        .tv_sec = (time_t)(target_ns / UINT64_C(1000000000)),
        .tv_nsec = (long)(target_ns % UINT64_C(1000000000))
    };
    while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, NULL) == EINTR) {
        if (g_stop) break;
    }
}

static int parse_scenario(const char *s) {
    if (!strcmp(s, "clean")) return TL_SCEN_CLEAN;
    if (!strcmp(s, "cache_retimestamp")) return TL_SCEN_CACHE_RETIMESTAMP;
    if (!strcmp(s, "calibration_mix")) return TL_SCEN_CALIBRATION_MIX;
    if (!strcmp(s, "unknown_lineage")) return TL_SCEN_UNKNOWN_LINEAGE;
    if (!strcmp(s, "unmodeled_slip")) return TL_SCEN_UNMODELED_SLIP;
    return -1;
}

static int parse_method(const char *s) {
    if (!strcmp(s, "latest_pose")) return TL_METH_LATEST_POSE;
    if (!strcmp(s, "header_alignment")) return TL_METH_HEADER_ALIGNMENT;
    if (!strcmp(s, "gate_only")) return TL_METH_GATE_ONLY;
    if (!strcmp(s, "timelens")) return TL_METH_TIMELENS;
    return -1;
}

static const char *scenario_name(uint32_t id) {
    static const char *names[] = {
        "clean", "cache_retimestamp", "calibration_mix",
        "unknown_lineage", "unmodeled_slip"
    };
    return id < TL_SCEN_COUNT ? names[id] : "unknown";
}

static const char *method_name(uint32_t id) {
    static const char *names[] = {
        "latest_pose", "header_alignment", "gate_only", "timelens"
    };
    return id < TL_METH_COUNT ? names[id] : "unknown";
}

static const char *state_name(uint32_t code) {
    static const char *names[] = { "IDLE", "TRACK", "BRAKE", "HOLD" };
    return code < 4u ? names[code] : "UNKNOWN";
}

static double compute_bound_m(double age_s) {
    /* Kinematic uncertainty bound E(h) = E0 + dv*h + 0.5*a*h^2 + v*dt + r_servo */
    const double e0 = 0.0008;
    const double dv = 0.008;
    const double amax = 0.25;
    const double dt_err = 0.001;
    const double v_err = 0.35;
    const double servo_res = 0.002;
    if (age_s < 0.0) age_s = 0.0;
    return e0 + dv * age_s + 0.5 * amax * age_s * age_s + v_err * dt_err + servo_res;
}

/* ============================================================================
 * ROLE 1: CACHE RELAY (Prio 40 SCHED_FIFO, name_attach, 3-IOV MsgReceivev)
 * ============================================================================ */
static int run_relay(uint32_t scenario_id, uint64_t t0_ns) {
    (void)pthread_setname_np(pthread_self(), "tl_cache_relay");
    name_attach_t *att = name_attach(NULL, TL_RELAY_SERVICE, 0);
    if (!att) {
        perror("relay name_attach");
        return EXIT_FAILURE;
    }
    fprintf(stderr, "tl_cache_relay ready: pid=%ld scenario=%s\n",
            (long)getpid(), scenario_name(scenario_id));

    tl_relay_frame latest, held;
    int have_latest = 0, have_held = 0;
    memset(&latest, 0, sizeof(latest));
    memset(&held, 0, sizeof(held));

    uint64_t pushes = 0, pulls = 0;
    union { tl_relay_hdr hdr; struct _pulse pulse; } first;
    tl_token tok;
    tl_relay_payload pay;
    struct _msg_info info;
    iov_t riov[3];

    while (!g_stop) {
        uint64_t wake = mono_ns() + 100 * TL_MS_NS;
        SETIOV(&riov[0], &first, sizeof(tl_relay_hdr));
        SETIOV(&riov[1], &tok, sizeof(tok));
        SETIOV(&riov[2], &pay, sizeof(pay));
        if (TimerTimeout(CLOCK_MONOTONIC, TIMER_ABSTIME | _NTO_TIMEOUT_RECEIVE,
                         NULL, &wake, NULL) == -1) break;
        rcvid_t rcvid = MsgReceivev(att->chid, riov, 3, &info);
        if (rcvid == (rcvid_t)-1) {
            if (errno == ETIMEDOUT || errno == EINTR) continue;
            perror("relay MsgReceivev");
            break;
        }
        if (rcvid == 0) {
            if (first.pulse.code == _PULSE_CODE_DISCONNECT) {
                (void)ConnectDetach(first.pulse.scoid);
            } else if (first.pulse.code == _PULSE_CODE_UNBLOCK) {
                rcvid_t c = (rcvid_t)first.pulse.value.sival_long;
                (void)MsgError(c, -1);
            }
            continue;
        }
        if (first.hdr.type == _IO_CONNECT) {
            (void)MsgReply(rcvid, EOK, NULL, 0);
            continue;
        }
        if (first.hdr.type == TL_RELAY_MSG_CFG) {
            scenario_id = first.hdr.scenario_id;
            t0_ns = first.hdr.emitted_ns;
            have_latest = 0;
            have_held = 0;
            (void)MsgReply(rcvid, EOK, NULL, 0);
            continue;
        }
        if (first.hdr.type == TL_RELAY_MSG_PUSH) {
            uint64_t now = mono_ns();
            double elapsed = (now >= t0_ns) ? (double)(now - t0_ns) / 1e9 : 0.0;
            latest.hdr = first.hdr;
            latest.token = tok;
            latest.payload = pay;
            have_latest = 1;
            /* Snapshot clean frame right before the 1.0 s fault window */
            if (elapsed >= 0.85 && elapsed < 1.00) {
                held = latest;
                have_held = 1;
            }
            ++pushes;
            (void)TraceEvent(_NTO_TRACE_INSERTSUSEREVENT, TL_EV_RELAY_TX,
                             (int)(uint32_t)pay.frame_seq, (int)scenario_id);
            (void)MsgReply(rcvid, EOK, NULL, 0);
            continue;
        }
        if (first.hdr.type == TL_RELAY_MSG_PULL) {
            uint64_t now = mono_ns();
            double elapsed = (now >= t0_ns) ? (double)(now - t0_ns) / 1e9 : 0.0;
            tl_relay_frame out;
            memset(&out, 0, sizeof(out));
            if (have_latest) {
                out = latest;
                int in_fault = (elapsed >= 1.00 && elapsed <= 1.90);
                if (in_fault && scenario_id == TL_SCEN_CACHE_RETIMESTAMP && have_held) {
                    /* Republish old payload & original immutable tl_token,
                     * but overwrite ONLY the conventional message header timestamp! */
                    out = held;
                    out.hdr.header_ns = (now > 2 * TL_MS_NS) ? (now - 2 * TL_MS_NS) : now;
                    out.hdr.emitted_ns = now;
                    out.token.flags = (uint16_t)(out.token.flags | TL_F_RELAYED);
                    out.payload.retimestamped_injected = 1u;
                } else if (in_fault && scenario_id == TL_SCEN_UNKNOWN_LINEAGE) {
                    /* Strip provenance attestation without changing numerical values */
                    out.token.flags = (uint16_t)(out.token.flags | TL_F_UNVERIFIED);
                    out.payload.lineage_unknown = 1u;
                }
            } else {
                out.payload.frame_seq = -1;
            }
            ++pulls;
            iov_t siov[3];
            SETIOV(&siov[0], &out.hdr, sizeof(out.hdr));
            SETIOV(&siov[1], &out.token, sizeof(out.token));
            SETIOV(&siov[2], &out.payload, sizeof(out.payload));
            (void)MsgReplyv(rcvid, EOK, siov, 3);
            continue;
        }
        (void)MsgError(rcvid, ENOSYS);
    }

    fprintf(stderr, "tl_cache_relay exit: pushes=%" PRIu64 " pulls=%" PRIu64 "\n",
            pushes, pulls);
    (void)name_detach(att, 0);
    return EXIT_SUCCESS;
}

/* ============================================================================
 * ROLE 2: POSE PUBLISHER (Prio 55 SCHED_FIFO, 100 Hz -> /dev/timelens/pose)
 * ============================================================================ */
static int run_posepub(double duration_s) {
    (void)pthread_setname_np(pthread_self(), "tl_pose_pub");
    int act_fd = open(TL_ACTUATOR_PATH, O_RDWR);
    int pose_fd = open(TL_POSE_PATH, O_RDWR);
    if (act_fd == -1 || pose_fd == -1) {
        perror("posepub open");
        return EXIT_FAILURE;
    }

    uint64_t t_start = mono_ns();
    uint64_t period = 40 * TL_MS_NS; /* 25 Hz dense pose history */
    uint64_t next_tick = t_start;
    uint64_t count = 0;

    while (!g_stop) {
        uint64_t now = mono_ns();
        if ((double)(now - t_start) / 1e9 > duration_s + 0.30) break;

        tl_act_sensor_msg sm;
        memset(&sm, 0, sizeof(sm));
        sm.query_ns = now;
        if (devctl(act_fd, DCMD_TL_ACT_GET_SENSOR, &sm, sizeof(sm), NULL) == EOK) {
            tl_pose_sample_msg pm = {
                .timestamp_ns = sm.capture_ns,
                .camera_x_m = sm.camera_x_m,
                .calib_id = sm.active_calib_id,
                .session_epoch = 1u
            };
            (void)devctl(pose_fd, DCMD_TL_POSE_PUBLISH, &pm, sizeof(pm), NULL);
            ++count;
        }
        next_tick += period;
        uint64_t after = mono_ns();
        if (next_tick > after) sleep_abs_ns(next_tick);
        else next_tick = after;
    }

    fprintf(stderr, "tl_pose_pub exit: published=%" PRIu64 "\n", count);
    close(pose_fd);
    close(act_fd);
    return EXIT_SUCCESS;
}

/* ============================================================================
 * ROLE 3: VISION NODE (Prio 35 SCHED_FIFO, 30 Hz + 2 workers @ 55 ms delay)
 * ============================================================================ */
typedef struct vision_job {
    int64_t  frame_seq;
    uint64_t release_ns;
    uint64_t capture_ns;
    double   relative_x_m;
    double   belt_hat_mps;
    uint32_t active_calib_id;
    uint32_t frame_calib_id;
    uint32_t scenario_id;
} vision_job;

typedef struct worker_ctx {
    int worker_id;
    int relay_coid;
    pthread_mutex_t mu;
    pthread_cond_t  cv;
    int has_job;
    int done;
    vision_job job;
    uint64_t released;
    uint64_t completed;
    uint64_t dropped_overwritten;
    uint64_t deadline_misses;
    uint64_t max_resp_us;
} worker_ctx;

static void *vision_worker(void *arg) {
    worker_ctx *w = (worker_ctx *)arg;
    char tname[32];
    snprintf(tname, sizeof(tname), "tl_vis_w%d", w->worker_id);
    (void)pthread_setname_np(pthread_self(), tname);

    const uint64_t work_ns = 45 * TL_MS_NS;
    const uint64_t deadline_ns = 75 * TL_MS_NS;

    for (;;) {
        pthread_mutex_lock(&w->mu);
        while (!w->has_job && !w->done) {
            pthread_cond_wait(&w->cv, &w->mu);
        }
        if (!w->has_job && w->done) {
            pthread_mutex_unlock(&w->mu);
            break;
        }
        vision_job j = w->job;
        w->has_job = 0;
        pthread_mutex_unlock(&w->mu);

        /* Real CLOCK_MONOTONIC 55 ms perception processing stage */
        sleep_abs_ns(j.capture_ns + work_ns);
        uint64_t done_ns = mono_ns();
        uint64_t resp_ns = (done_ns >= j.release_ns) ? (done_ns - j.release_ns) : 0;
        uint64_t resp_us = resp_ns / TL_US_NS;
        if (resp_us > w->max_resp_us) w->max_resp_us = resp_us;
        if (resp_ns > deadline_ns) ++w->deadline_misses;
        ++w->completed;

        (void)TraceEvent(_NTO_TRACE_INSERTSUSEREVENT, TL_EV_VISION_DONE,
                         (int)(uint32_t)j.frame_seq, (int)(uint32_t)resp_us);

        tl_relay_frame f;
        memset(&f, 0, sizeof(f));
        f.hdr.type = TL_RELAY_MSG_PUSH;
        f.hdr.version = 1;
        f.hdr.scenario_id = j.scenario_id;
        f.hdr.seq = (uint64_t)j.frame_seq;
        f.hdr.emitted_ns = done_ns;
        f.hdr.header_ns = j.capture_ns; /* Honest capture timestamp in clean mode */
        f.hdr.vision_release_ns = j.release_ns;
        f.hdr.vision_done_ns = done_ns;

        tl_leaf(&f.token, j.capture_ns, j.frame_calib_id, 1, 1, 1, 1);

        f.payload.frame_seq = j.frame_seq;
        f.payload.relative_x_m = j.relative_x_m;
        f.payload.belt_hat_mps = j.belt_hat_mps;
        f.payload.active_calib_id = j.active_calib_id;
        f.payload.frame_calib_id = j.frame_calib_id;
        f.payload.lineage_unknown = 0;
        f.payload.retimestamped_injected = 0;

        iov_t siov[3];
        SETIOV(&siov[0], &f.hdr, sizeof(f.hdr));
        SETIOV(&siov[1], &f.token, sizeof(f.token));
        SETIOV(&siov[2], &f.payload, sizeof(f.payload));
        uint64_t rpc_dl = mono_ns() + 50 * TL_MS_NS;
        if (TimerTimeout(CLOCK_MONOTONIC,
                         TIMER_ABSTIME | _NTO_TIMEOUT_SEND | _NTO_TIMEOUT_REPLY,
                         NULL, &rpc_dl, NULL) != -1) {
            (void)MsgSendv(w->relay_coid, siov, 3, NULL, 0);
        }
    }
    return NULL;
}

static int run_vision(uint32_t scenario_id, double duration_s, const char *stats_out) {
    (void)pthread_setname_np(pthread_self(), "tl_vision_node");
    int act_fd = open(TL_ACTUATOR_PATH, O_RDWR);
    int coid = name_open(TL_RELAY_SERVICE, 0);
    if (act_fd == -1 || coid == -1) {
        perror("vision open");
        return EXIT_FAILURE;
    }

    worker_ctx workers[2];
    pthread_t tids[2];
    for (int i = 0; i < 2; ++i) {
        memset(&workers[i], 0, sizeof(workers[i]));
        workers[i].worker_id = i;
        workers[i].relay_coid = coid;
        pthread_mutex_init(&workers[i].mu, NULL);
        pthread_cond_init(&workers[i].cv, NULL);
        pthread_create(&tids[i], NULL, vision_worker, &workers[i]);
    }

    uint64_t t_start = mono_ns();
    uint64_t period = 50 * TL_MS_NS; /* 20 Hz camera capture + 2 workers @ 55 ms */
    uint64_t next_tick = t_start;
    int64_t frame_seq = 1;

    while (!g_stop) {
        uint64_t now = mono_ns();
        if ((double)(now - t_start) / 1e9 > duration_s + 0.10) break;

        tl_act_sensor_msg sm;
        memset(&sm, 0, sizeof(sm));
        sm.query_ns = now;
        if (devctl(act_fd, DCMD_TL_ACT_GET_SENSOR, &sm, sizeof(sm), NULL) == EOK) {
            worker_ctx *w = &workers[(frame_seq - 1) & 1];
            pthread_mutex_lock(&w->mu);
            if (w->has_job) ++w->dropped_overwritten;
            ++w->released;
            w->job = (vision_job){
                .frame_seq = frame_seq,
                .release_ns = now,
                .capture_ns = sm.capture_ns,
                .relative_x_m = sm.relative_x_m,
                .belt_hat_mps = sm.belt_hat_mps,
                .active_calib_id = sm.active_calib_id,
                .frame_calib_id = sm.frame_calib_id,
                .scenario_id = scenario_id
            };
            w->has_job = 1;
            pthread_cond_signal(&w->cv);
            pthread_mutex_unlock(&w->mu);
            ++frame_seq;
        }
        next_tick += period;
        uint64_t after = mono_ns();
        if (next_tick > after) sleep_abs_ns(next_tick);
        else next_tick = after;
    }

    for (int i = 0; i < 2; ++i) {
        pthread_mutex_lock(&workers[i].mu);
        workers[i].done = 1;
        pthread_cond_signal(&workers[i].cv);
        pthread_mutex_unlock(&workers[i].mu);
        pthread_join(tids[i], NULL);
    }

    uint64_t total_released = workers[0].released + workers[1].released;
    uint64_t total_jobs = workers[0].completed + workers[1].completed;
    uint64_t total_dropped = workers[0].dropped_overwritten + workers[1].dropped_overwritten;
    uint64_t total_misses = workers[0].deadline_misses + workers[1].deadline_misses;
    uint64_t max_resp = workers[0].max_resp_us > workers[1].max_resp_us
                        ? workers[0].max_resp_us : workers[1].max_resp_us;

    FILE *fp = stats_out ? fopen(stats_out, "w") : stdout;
    if (fp) {
        fprintf(fp, "{\"scenario\":\"%s\",\"vision_released\":%" PRIu64
                    ",\"vision_jobs\":%" PRIu64 ",\"vision_dropped_overwritten\":%" PRIu64
                    ",\"vision_deadline_ms\":75,\"vision_deadline_misses\":%" PRIu64
                    ",\"max_vision_response_ms\":%.3f}\n",
                scenario_name(scenario_id), total_released, total_jobs,
                total_dropped, total_misses, (double)max_resp / 1000.0);
        if (stats_out) fclose(fp);
    }
    name_close(coid);
    close(act_fd);
    return EXIT_SUCCESS;
}

/* ============================================================================
 * ROLE 4: CONTROLLER (Prio 50 SCHED_FIFO, 50 Hz closed-loop over QNX IPC)
 * ============================================================================ */
static int run_controller(uint32_t scenario_id, uint32_t method_id, uint32_t seed,
                          double duration_s, const char *trace_out) {
    (void)pthread_setname_np(pthread_self(), "tl_controller");
    int act_fd = open(TL_ACTUATOR_PATH, O_RDWR);
    int pose_fd = open(TL_POSE_PATH, O_RDWR);
    int relay_coid = name_open(TL_RELAY_SERVICE, 0);
    if (act_fd == -1 || pose_fd == -1 || relay_coid == -1) {
        perror("controller open");
        return EXIT_FAILURE;
    }

    FILE *tfp = trace_out ? fopen(trace_out, "w") : NULL;
    uint64_t t0 = mono_ns();

    /* Reset actuator plant & pose buffer & relay scenario synchronously */
    tl_act_reset_msg rst = {
        .scenario_id = scenario_id,
        .method_id = method_id,
        .seed = seed,
        .reserved = 0,
        .episode_t0_ns = t0
    };
    (void)devctl(act_fd, DCMD_TL_ACT_RESET, &rst, sizeof(rst), NULL);
    (void)devctl(pose_fd, DCMD_TL_POSE_RESET, NULL, 0, NULL);

    tl_relay_hdr cfg_hdr;
    memset(&cfg_hdr, 0, sizeof(cfg_hdr));
    cfg_hdr.type = TL_RELAY_MSG_CFG;
    cfg_hdr.version = 1;
    cfg_hdr.scenario_id = scenario_id;
    cfg_hdr.emitted_ns = t0;
    (void)MsgSend(relay_coid, &cfg_hdr, sizeof(cfg_hdr), NULL, 0);

    const uint64_t period_ns = 40 * TL_MS_NS; /* 25 Hz real-time control */
    const uint64_t pose_gap_ns = 120 * TL_MS_NS;
    const uint64_t skew_ns = 30 * TL_MS_NS;
    const uint64_t pred_horizon_ns = 215 * TL_MS_NS;
    uint64_t next_tick = t0 + period_ns;
    uint64_t seq = 0;

    /* Summary metrics */
    uint64_t ready_ticks = 0, accepted_ticks = 0, rejected_ticks = 0;
    uint64_t vm_stalls = 0, ctrl_deadline_misses = 0;
    uint64_t eval_cycles_min = UINT64_MAX, eval_cycles_max = 0, eval_cycles_sum = 0, eval_samples = 0;
    double max_accel = 0.0;
    int have_pick = 0, pick_accepted = 0, pick_hit = 0;
    uint32_t pick_reasons = 0;
    double pick_err_mm = NAN, pick_bound_mm = NAN;
    double pick_capture_s = NAN, pick_header_s = NAN, pick_pose_s = NAN;
    int64_t pick_frame_seq = -1;
    uint32_t pick_calib = 0;
    int have_recovery = 0, recovered = 0;
    double recovery_err_mm = NAN;

    while (!g_stop) {
        sleep_abs_ns(next_tick);
        uint64_t tick_start = mono_ns();
        double elapsed = (double)(tick_start - t0) / 1e9;
        if (elapsed > duration_s + 0.01) break;
        ++seq;

        /* 1) Pull latest 3-IOV frame from tl_cache_relay (Priority Inheritance!) */
        tl_relay_hdr pull_hdr;
        memset(&pull_hdr, 0, sizeof(pull_hdr));
        pull_hdr.type = TL_RELAY_MSG_PULL;
        pull_hdr.version = 1;
        pull_hdr.seq = seq;

        tl_relay_frame frame;
        memset(&frame, 0, sizeof(frame));
        iov_t siov_pull, riov[3];
        SETIOV(&siov_pull, &pull_hdr, sizeof(pull_hdr));
        SETIOV(&riov[0], &frame.hdr, sizeof(frame.hdr));
        SETIOV(&riov[1], &frame.token, sizeof(frame.token));
        SETIOV(&riov[2], &frame.payload, sizeof(frame.payload));
        uint64_t rpc_dl = mono_ns() + 30 * TL_MS_NS;
        long rstatus = -1;
        if (TimerTimeout(CLOCK_MONOTONIC,
                         TIMER_ABSTIME | _NTO_TIMEOUT_SEND | _NTO_TIMEOUT_REPLY,
                         NULL, &rpc_dl, NULL) != -1) {
            rstatus = MsgSendv(relay_coid, &siov_pull, 1, riov, 3);
        }

        if (rstatus != 0 || frame.payload.frame_seq <= 0) {
            next_tick += period_ns;
            continue;
        }
        ++ready_ticks;

        /* 2) Query /dev/timelens/pose via devctl */
        uint64_t now = mono_ns();
        uint64_t capture_ns = frame.token.obs_min_ns;
        uint64_t header_ns = frame.hdr.header_ns;
        uint64_t pose_query_ns = now;
        double pose_x = NAN;
        tl_token pose_tok, belt_tok, fused_a, fused_b, predicted;
        memset(&pose_tok, 0, sizeof(pose_tok));

        if (method_id == TL_METH_LATEST_POSE || method_id == TL_METH_GATE_ONLY) {
            tl_pose_latest_msg lm;
            memset(&lm, 0, sizeof(lm));
            if (devctl(pose_fd, DCMD_TL_POSE_LATEST, &lm, sizeof(lm), NULL) == EOK && lm.found) {
                pose_x = lm.pose_x_m;
                pose_query_ns = lm.timestamp_ns;
                pose_tok = lm.token;
            }
        } else {
            pose_query_ns = (method_id == TL_METH_TIMELENS) ? capture_ns : header_ns;
            tl_pose_interp_msg im;
            memset(&im, 0, sizeof(im));
            im.target_ns = pose_query_ns;
            im.now_ns = now;
            im.max_gap_ns = pose_gap_ns;
            if (devctl(pose_fd, DCMD_TL_POSE_INTERP, &im, sizeof(im), NULL) == EOK && im.found) {
                pose_x = im.pose_x_m;
                pose_tok = im.token;
            } else {
                /* Fallback to latest if header_ns is slightly ahead of pose ring */
                tl_pose_latest_msg lm;
                memset(&lm, 0, sizeof(lm));
                if (devctl(pose_fd, DCMD_TL_POSE_LATEST, &lm, sizeof(lm), NULL) == EOK && lm.found) {
                    pose_x = lm.pose_x_m;
                    pose_tok = lm.token;
                }
            }
        }

        double target_x = NAN;
        double age_s = (now >= capture_ns) ? (double)(now - capture_ns) / 1e9 : 0.0;
        if (isfinite(pose_x)) {
            if (method_id == TL_METH_LATEST_POSE || method_id == TL_METH_GATE_ONLY) {
                target_x = frame.payload.relative_x_m + pose_x;
            } else {
                double pred_dt = (now >= pose_query_ns) ? (double)(now - pose_query_ns) / 1e9 : 0.0;
                target_x = frame.payload.relative_x_m + pose_x + frame.payload.belt_hat_mps * pred_dt;
            }
        }

        /* 3) Fuse camera + pose + belt tokens and predict to action time */
        tl_leaf(&belt_tok, capture_ns, frame.payload.frame_calib_id, 1, 1, 1, 4);
        tl_fuse(&fused_a, &frame.token, &pose_tok, skew_ns);
        tl_fuse(&fused_b, &fused_a, &belt_tok, skew_ns);
        tl_predict(&predicted, &fused_b, now, pred_horizon_ns);

        int is_pick_tick = (!have_pick && elapsed >= 1.50);
        double bound_m = compute_bound_m(age_s);

        tl_act_cmd_msg cmd;
        memset(&cmd, 0, sizeof(cmd));
        cmd.seq = seq;
        cmd.emitted_ns = now;
        cmd.expires_at_ns = now + 40 * TL_MS_NS;
        cmd.capture_ns = capture_ns;
        cmd.header_ns = header_ns;
        cmd.pose_query_ns = pose_query_ns;
        cmd.frame_seq = frame.payload.frame_seq;
        cmd.target_x_m = target_x;
        cmd.belt_hat_mps = frame.payload.belt_hat_mps;
        cmd.bound_m = bound_m;
        cmd.method_id = method_id;
        cmd.scenario_id = scenario_id;
        cmd.close_requested = is_pick_tick ? 1u : 0u;
        cmd.header_valid = isfinite(target_x) ? 1u : 0u;
        cmd.token = predicted;

        (void)TraceEvent(_NTO_TRACE_INSERTSUSEREVENT, TL_EV_CTRL_SEND,
                         (int)(uint32_t)seq, (int)method_id);

        if (devctl(act_fd, DCMD_TL_ACT_TIER1_CMD, &cmd, sizeof(cmd), NULL) == EOK) {
            if (cmd.accepted) ++accepted_ticks; else ++rejected_ticks;
            if (cmd.vm_stall) ++vm_stalls;
            if (cmd.commanded_accel_mps2 > max_accel) max_accel = cmd.commanded_accel_mps2;
            if (cmd.eval_cycles > 0) {
                if (cmd.eval_cycles < eval_cycles_min) eval_cycles_min = cmd.eval_cycles;
                if (cmd.eval_cycles > eval_cycles_max) eval_cycles_max = cmd.eval_cycles;
                eval_cycles_sum += cmd.eval_cycles;
                ++eval_samples;
            }
            if (is_pick_tick) {
                have_pick = 1;
                pick_accepted = (int)cmd.accepted;
                pick_hit = (cmd.accepted && cmd.error_mm <= 8.0) ? 1 : 0;
                pick_reasons = cmd.reasons;
                pick_err_mm = cmd.error_mm;
                pick_bound_mm = bound_m * 1000.0;
                pick_capture_s = (capture_ns >= t0) ? (double)(capture_ns - t0) / 1e9 : 0.0;
                pick_header_s = (header_ns >= t0) ? (double)(header_ns - t0) / 1e9 : 0.0;
                pick_pose_s = (pose_query_ns >= t0) ? (double)(pose_query_ns - t0) / 1e9 : 0.0;
                pick_frame_seq = frame.payload.frame_seq;
                pick_calib = frame.payload.frame_calib_id;
            }
            if (!have_recovery && elapsed >= 2.75) {
                have_recovery = 1;
                recovery_err_mm = cmd.error_mm;
                recovered = (cmd.accepted && cmd.error_mm <= 8.0) ? 1 : 0;
            }
            if (tfp) {
                fprintf(tfp, "{\"t\":%.4f,\"seq\":%" PRIu64 ",\"object\":%.6f,"
                             "\"gripper\":%.6f,\"target\":%.6f,\"error_mm\":%.3f,"
                             "\"accepted\":%" PRIu32 ",\"reasons\":%" PRIu32 ","
                             "\"state\":\"%s\",\"eval_cycles\":%" PRIu64 ","
                             "\"frame_seq\":%" PRId64 ",\"close\":%" PRIu32 "}\n",
                        elapsed, seq, cmd.object_truth_x_m, cmd.gripper_x_m,
                        isfinite(target_x) ? target_x : 0.0, cmd.error_mm,
                        cmd.accepted, cmd.reasons, state_name(cmd.state_code),
                        cmd.eval_cycles, frame.payload.frame_seq, cmd.close_requested);
            }
        }

        uint64_t tick_done = mono_ns();
        if (tick_done - tick_start > period_ns) ++ctrl_deadline_misses;
        next_tick += period_ns;
        if (next_tick < tick_done) next_tick = tick_done;
    }

    if (tfp) fclose(tfp);

    uint64_t cps = (uint64_t)SYSPAGE_ENTRY(qtime)->cycles_per_sec;
    double mean_ns = eval_samples ? ((double)eval_cycles_sum / (double)eval_samples) * 1e9 / (double)cps : 0.0;
    double min_ns  = eval_samples ? (double)eval_cycles_min * 1e9 / (double)cps : 0.0;
    double max_ns  = eval_samples ? (double)eval_cycles_max * 1e9 / (double)cps : 0.0;

    printf("{\"scenario\":\"%s\",\"method\":\"%s\",\"seed\":%" PRIu32
           ",\"qnx_real_time\":true,\"control_hz\":25,\"cycles_per_sec\":%" PRIu64
           ",\"ready_ticks\":%" PRIu64 ",\"accepted_ticks\":%" PRIu64
           ",\"rejected_ticks\":%" PRIu64 ",\"ctrl_deadline_misses\":%" PRIu64
           ",\"vm_stalls\":%" PRIu64 ",\"close_accepted\":%s,\"hit\":%s,\"blocked\":%s"
           ",\"pick_reasons\":%" PRIu32 ",\"pick_error_mm\":%.3f,\"pick_bound_mm\":%.3f"
           ",\"pick_capture_s\":%.4f,\"pick_header_s\":%.4f,\"pick_pose_s\":%.4f"
           ",\"pick_frame_seq\":%" PRId64 ",\"pick_calib\":%" PRIu32
           ",\"recovered\":%s,\"recovery_error_mm\":%.3f"
           ",\"max_command_accel_mps2\":%.3f"
           ",\"eval_samples\":%" PRIu64 ",\"eval_min_ns\":%.1f,\"eval_mean_ns\":%.1f,\"eval_max_ns\":%.1f}\n",
           scenario_name(scenario_id), method_name(method_id), seed, cps,
           ready_ticks, accepted_ticks, rejected_ticks, ctrl_deadline_misses, vm_stalls,
           pick_accepted ? "true" : "false",
           pick_hit ? "true" : "false",
           pick_accepted ? "false" : "true",
           pick_reasons,
           isfinite(pick_err_mm) ? pick_err_mm : -1.0,
           isfinite(pick_bound_mm) ? pick_bound_mm : -1.0,
           isfinite(pick_capture_s) ? pick_capture_s : -1.0,
           isfinite(pick_header_s) ? pick_header_s : -1.0,
           isfinite(pick_pose_s) ? pick_pose_s : -1.0,
           pick_frame_seq, pick_calib,
           recovered ? "true" : "false",
           isfinite(recovery_err_mm) ? recovery_err_mm : -1.0,
           max_accel, eval_samples, min_ns, mean_ns, max_ns);

    name_close(relay_coid);
    close(pose_fd);
    close(act_fd);
    return EXIT_SUCCESS;
}

/* ============================================================================
 * ROLE 5: EXPORTER (Prio 10 SCHED_RR, Lock-free SPSC SHM Ring -> JSONL)
 * ============================================================================ */
static int run_exporter(const char *out_path) {
    (void)pthread_setname_np(pthread_self(), "tl_exporter");
    int shm_fd = shm_open(TL_SHM_RING_NAME, O_RDWR, 0666);
    if (shm_fd == -1) {
        perror("exporter shm_open");
        return EXIT_FAILURE;
    }
    tl_shm_ring *ring = mmap(NULL, sizeof(tl_shm_ring), PROT_READ | PROT_WRITE,
                             MAP_SHARED, shm_fd, 0);
    close(shm_fd);
    if (ring == MAP_FAILED) {
        perror("exporter mmap");
        return EXIT_FAILURE;
    }

    FILE *fp = fopen(out_path, "w");
    if (!fp) {
        perror("exporter fopen");
        munmap(ring, sizeof(*ring));
        return EXIT_FAILURE;
    }

    uint64_t exported = 0;
    while (!g_stop) {
        uint64_t head = atomic_load_explicit(&ring->head, memory_order_acquire);
        uint64_t tail = atomic_load_explicit(&ring->tail, memory_order_relaxed);
        while (tail < head) {
            const tl_evidence_rec *r = &ring->slots[tail % ring->capacity];
            fprintf(fp, "{\"seq\":%" PRIu64 ",\"scenario\":\"%s\",\"method\":\"%s\","
                        "\"elapsed_s\":%.4f,\"decision_ns\":%" PRIu64 ","
                        "\"capture_ns\":%" PRIu64 ",\"header_ns\":%" PRIu64 ","
                        "\"eval_cycles\":%" PRIu64 ",\"reasons\":%" PRIu32 ","
                        "\"accepted\":%" PRIu32 ",\"state\":\"%s\","
                        "\"close\":%" PRIu32 ",\"error_mm\":%.3f,\"vm_stall\":%" PRIu32 "}\n",
                    r->seq, scenario_name(r->scenario_id), method_name(r->method_id),
                    r->elapsed_s, r->decision_ns, r->capture_ns, r->header_ns,
                    r->eval_cycles, r->reasons, r->accepted, state_name(r->state_code),
                    r->close_requested, r->error_mm, r->vm_stall);
            ++tail;
            ++exported;
        }
        atomic_store_explicit(&ring->tail, tail, memory_order_release);
        fflush(fp);
        struct timespec ts = { 0, 15 * 1000 * 1000L };
        nanosleep(&ts, NULL);
    }

    /* Final drain on SIGTERM */
    uint64_t head = atomic_load_explicit(&ring->head, memory_order_acquire);
    uint64_t tail = atomic_load_explicit(&ring->tail, memory_order_relaxed);
    while (tail < head) {
        const tl_evidence_rec *r = &ring->slots[tail % ring->capacity];
        fprintf(fp, "{\"seq\":%" PRIu64 ",\"scenario\":\"%s\",\"method\":\"%s\","
                    "\"elapsed_s\":%.4f,\"decision_ns\":%" PRIu64 ","
                    "\"capture_ns\":%" PRIu64 ",\"header_ns\":%" PRIu64 ","
                    "\"eval_cycles\":%" PRIu64 ",\"reasons\":%" PRIu32 ","
                    "\"accepted\":%" PRIu32 ",\"state\":\"%s\","
                    "\"close\":%" PRIu32 ",\"error_mm\":%.3f,\"vm_stall\":%" PRIu32 "}\n",
                r->seq, scenario_name(r->scenario_id), method_name(r->method_id),
                r->elapsed_s, r->decision_ns, r->capture_ns, r->header_ns,
                r->eval_cycles, r->reasons, r->accepted, state_name(r->state_code),
                r->close_requested, r->error_mm, r->vm_stall);
        ++tail;
        ++exported;
    }
    atomic_store_explicit(&ring->tail, tail, memory_order_release);
    fclose(fp);

    fprintf(stderr, "tl_exporter exit: exported=%" PRIu64 " total_written=%" PRIu64
                    " dropped=%" PRIu64 "\n",
            exported,
            (uint64_t)atomic_load(&ring->total_written),
            (uint64_t)atomic_load(&ring->dropped_events));
    munmap(ring, sizeof(*ring));
    return EXIT_SUCCESS;
}

int main(int argc, char **argv) {
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_signal;
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);

    uint64_t zero_tol = 0;
    (void)procmgr_timer_tolerance(0, &zero_tol, NULL);

    const char *role = NULL;
    const char *scen_str = "clean";
    const char *meth_str = "timelens";
    const char *out_path = NULL;
    double duration_s = 3.0;
    uint32_t seed = 10000;

    for (int i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--role") && i + 1 < argc) role = argv[++i];
        else if (!strcmp(argv[i], "--scenario") && i + 1 < argc) scen_str = argv[++i];
        else if (!strcmp(argv[i], "--method") && i + 1 < argc) meth_str = argv[++i];
        else if (!strcmp(argv[i], "--out") && i + 1 < argc) out_path = argv[++i];
        else if (!strcmp(argv[i], "--duration") && i + 1 < argc) duration_s = atof(argv[++i]);
        else if (!strcmp(argv[i], "--seed") && i + 1 < argc) seed = (uint32_t)strtoul(argv[++i], NULL, 10);
    }
    if (!role) {
        fprintf(stderr, "usage: %s --role relay|posepub|vision|controller|exporter [options]\n", argv[0]);
        return EXIT_FAILURE;
    }

    int scen = parse_scenario(scen_str);
    int meth = parse_method(meth_str);
    if (scen < 0 || meth < 0) {
        fprintf(stderr, "invalid scenario or method\n");
        return EXIT_FAILURE;
    }

    if (!strcmp(role, "relay"))      return run_relay((uint32_t)scen, mono_ns());
    if (!strcmp(role, "posepub"))    return run_posepub(duration_s);
    if (!strcmp(role, "vision"))     return run_vision((uint32_t)scen, duration_s, out_path);
    if (!strcmp(role, "controller")) return run_controller((uint32_t)scen, (uint32_t)meth, seed, duration_s, out_path);
    if (!strcmp(role, "exporter"))   return run_exporter(out_path ? out_path : "/tmp/tl_evidence.jsonl");

    fprintf(stderr, "unknown role: %s\n", role);
    return EXIT_FAILURE;
}
