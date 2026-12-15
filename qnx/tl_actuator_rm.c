/* QNX 8.0 Actuator Gate & Real-Time Closed-Loop Plant Resource Manager
 * (/dev/timelens/actuator).
 *
 * Native QNX 8.0 features exercised:
 *  - Resource Manager serving both Tier-1 devctl() and Tier-0 POSIX write()
 *  - Real CLOCK_MONOTONIC closed-loop plant & gripper kinematics
 *  - ClockCycles() core evaluation latency profiling (tl_evaluate() only)
 *  - Wait-free SPSC POSIX shared-memory evidence ring (/dev/shmem/timelens_evidence_ring)
 *    with atomic dropped-event accounting (never silently drops evidence)
 *  - TraceEvent(_NTO_TRACE_INSERTSUSEREVENT) markers for .kev correlation
 *  - procmgr_timer_tolerance() + procmgr_ability() least-privilege hardening
 */
#if !defined(__QNXNTO__)
#error "Build tl_actuator_rm.c with QNX SDP 8.0 qcc."
#endif

#include "tl_qnx_system.h"
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <math.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/dispatch.h>
#include <sys/iofunc.h>
#include <sys/mman.h>
#include <sys/neutrino.h>
#include <sys/procmgr.h>
#include <sys/resmgr.h>
#include <sys/syspage.h>
#include <sys/trace.h>
#include <time.h>
#include <unistd.h>

#define MAX_ACCEL_MPS2    4.0
#define MAX_VEL_MPS       1.5
#define KP_GAIN           8.0
#define GRASP_WINDOW_M    0.008
#define DISTINCT_RECOVERY 3u
#define AGE_BUDGET_NS     (220 * TL_MS_NS)
#define SKEW_BUDGET_NS    (30 * TL_MS_NS)
#define TARGET_ERR_NS     (40 * TL_MS_NS)
#define STALL_THRESH_NS   (95 * TL_MS_NS)

static volatile sig_atomic_t g_stop = 0;
static tl_shm_ring *g_ring = NULL;
static uint64_t g_tier1_evals = 0;
static uint64_t g_tier1_commits = 0;
static uint64_t g_tier1_inhibits = 0;
static uint64_t g_legacy_writes = 0;

typedef struct plant_state {
    uint32_t scenario_id;
    uint32_t method_id;
    uint32_t seed;
    uint64_t t0_ns;
    uint64_t last_tick_ns;
    double   gripper_x;
    double   gripper_v;
    int64_t  last_good_seq;
    uint32_t good_streak;
} plant_state;

static plant_state g_plant;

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

static double clamp_d(double v, double lo, double hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

/* Deterministic small sensor noise from seed and time index */
static double det_noise(uint32_t seed, uint64_t step, double amp) {
    uint64_t x = ((uint64_t)seed * UINT64_C(6364136223846793005)) ^
                 (step * UINT64_C(1442695040888963407));
    x ^= x >> 33;
    x *= UINT64_C(0xff51afd7ed558ccd);
    x ^= x >> 33;
    double u = (double)(x & UINT64_C(0xffffffff)) / (double)UINT64_C(0xffffffff);
    return (2.0 * u - 1.0) * amp;
}

static void eval_world(double elapsed_s, uint32_t scenario_id, uint32_t seed,
                       double *cam_x, double *obj_x, double *belt_hat,
                       uint32_t *slip_active) {
    double slip = 0.0;
    *slip_active = 0;
    if (scenario_id == TL_SCEN_UNMODELED_SLIP &&
        elapsed_s >= 1.48 && elapsed_s <= 1.60) {
        slip = 0.030; /* 30 mm unobserved object jump outside declared model */
        *slip_active = 1;
    }
    *cam_x = 0.05 + 1.00 * elapsed_s;
    *obj_x = 0.35 + 0.30 * elapsed_s + slip;
    uint64_t k = (uint64_t)(elapsed_s * 100.0);
    *belt_hat = 0.30 + det_noise(seed, k + 77u, 0.004);
}

static void ring_push(const tl_evidence_rec *rec) {
    if (!g_ring) return;
    uint64_t head = atomic_load_explicit(&g_ring->head, memory_order_relaxed);
    uint64_t tail = atomic_load_explicit(&g_ring->tail, memory_order_acquire);
    if (head - tail >= g_ring->capacity) {
        atomic_fetch_add_explicit(&g_ring->dropped_events, 1, memory_order_relaxed);
        return;
    }
    g_ring->slots[head % g_ring->capacity] = *rec;
    atomic_store_explicit(&g_ring->head, head + 1, memory_order_release);
    atomic_fetch_add_explicit(&g_ring->total_written, 1, memory_order_relaxed);
}

static int io_write(resmgr_context_t *ctp, io_write_t *msg, RESMGR_OCB_T *ocb) {
    int status = iofunc_write_verify(ctp, msg, ocb, NULL);
    if (status != EOK) return status;
    if ((msg->i.xtype & _IO_XTYPE_MASK) != _IO_XTYPE_NONE) return ENOSYS;
    size_t nbytes = msg->i.nbytes;
    if (nbytes < sizeof(tl_legacy_cmd)) return EINVAL;

    tl_legacy_cmd cmd;
    ssize_t r = resmgr_msgread(ctp, &cmd, sizeof(cmd), sizeof(msg->i));
    if (r != (ssize_t)sizeof(cmd)) return EBADMSG;

    ++g_legacy_writes;
    /* Update simple legacy plant velocity if finite */
    if (isfinite(cmd.velocity_mps)) {
        g_plant.gripper_v = clamp_d(cmd.velocity_mps, -MAX_VEL_MPS, MAX_VEL_MPS);
        g_plant.gripper_x += g_plant.gripper_v * 0.01;
    }
    _IO_SET_WRITE_NBYTES(ctp, (int64_t)nbytes);
    return _RESMGR_NPARTS(0);
}

static int io_devctl(resmgr_context_t *ctp, io_devctl_t *msg, RESMGR_OCB_T *ocb) {
    int status = iofunc_devctl_default(ctp, msg, ocb);
    if (status != _RESMGR_DEFAULT) return status;

    void *data = _DEVCTL_DATA(msg->i);
    size_t nbytes = 0;

    switch (msg->i.dcmd) {
    case DCMD_TL_ACT_RESET: {
        if (msg->i.nbytes < (int)sizeof(tl_act_reset_msg)) return EINVAL;
        const tl_act_reset_msg *r = (const tl_act_reset_msg *)data;
        memset(&g_plant, 0, sizeof(g_plant));
        g_plant.scenario_id = r->scenario_id;
        g_plant.method_id = r->method_id;
        g_plant.seed = r->seed;
        g_plant.t0_ns = r->episode_t0_ns ? r->episode_t0_ns : mono_ns();
        g_plant.last_tick_ns = g_plant.t0_ns;
        g_plant.gripper_x = 0.35; /* Initial aligned pick-axis position near conveyor start */
        g_plant.gripper_v = 0.0;
        g_plant.last_good_seq = -1;
        g_plant.good_streak = 0;
        break;
    }

    case DCMD_TL_ACT_GET_SENSOR: {
        if (msg->i.nbytes < (int)sizeof(tl_act_sensor_msg)) return EINVAL;
        tl_act_sensor_msg *s = (tl_act_sensor_msg *)data;
        uint64_t now = s->query_ns ? s->query_ns : mono_ns();
        double elapsed = (now >= g_plant.t0_ns)
                         ? (double)(now - g_plant.t0_ns) / 1e9 : 0.0;
        double cam_x = 0.0, obj_x = 0.0, belt_hat = 0.30;
        uint32_t slip = 0;
        eval_world(elapsed, g_plant.scenario_id, g_plant.seed,
                   &cam_x, &obj_x, &belt_hat, &slip);
        uint64_t step = (uint64_t)(elapsed * 500.0);
        double rel_noise = det_noise(g_plant.seed, step, 0.00015);
        s->active_calib_id = 3u;
        s->frame_calib_id = (g_plant.scenario_id == TL_SCEN_CALIBRATION_MIX &&
                             elapsed >= 1.0 && elapsed <= 1.9) ? 19u : 3u;
        /* Extrinsic calibration v19 has a 40 mm offset vs active calibration v3 */
        double calib_bias = (s->frame_calib_id != s->active_calib_id) ? 0.040 : 0.0;
        s->capture_ns = now;
        s->elapsed_s = elapsed;
        s->camera_x_m = cam_x;
        s->relative_x_m = (obj_x - cam_x) + calib_bias + rel_noise;
        s->belt_hat_mps = belt_hat;
        s->object_truth_x_m = obj_x;
        s->slip_active = slip;
        s->reserved = 0;
        nbytes = sizeof(*s);
        break;
    }

    case DCMD_TL_ACT_TIER1_CMD: {
        if (msg->i.nbytes < (int)sizeof(tl_act_cmd_msg)) return EINVAL;
        tl_act_cmd_msg *c = (tl_act_cmd_msg *)data;
        uint64_t now = mono_ns();
        uint64_t dt_ns = (now > g_plant.last_tick_ns) ? (now - g_plant.last_tick_ns) : (40 * TL_MS_NS);
        double dt_s = clamp_d((double)dt_ns / 1e9, 0.002, 0.080);
        uint32_t vm_stall = (dt_ns > STALL_THRESH_NS) ? 1u : 0u;
        double elapsed = (now >= g_plant.t0_ns) ? (double)(now - g_plant.t0_ns) / 1e9 : 0.0;

        double cam_x = 0.0, obj_x = 0.0, belt_hat = 0.30;
        uint32_t slip = 0;
        eval_world(elapsed, g_plant.scenario_id, g_plant.seed,
                   &cam_x, &obj_x, &belt_hat, &slip);

        tl_policy policy;
        tl_default_policy(&policy);
        policy.max_obs_age_ns = AGE_BUDGET_NS;
        policy.max_state_skew_ns = SKEW_BUDGET_NS;
        policy.max_target_error_ns = TARGET_ERR_NS;
        policy.required_source_mask = UINT64_C(7);
        policy.expected_calib_id = 3u;

        uint32_t reasons = 0;
        uint64_t eval_cycles = 0;
        if (!isfinite(c->target_x_m) || !isfinite(c->belt_hat_mps)) {
            reasons |= TL_R_BAD_CMD;
        }
        if (c->expires_at_ns != 0 && now > c->expires_at_ns) {
            reasons |= TL_R_EXPIRED_CMD;
        }

        if (c->method_id == TL_METH_TIMELENS || c->method_id == TL_METH_GATE_ONLY) {
            uint64_t t_cyc0 = ClockCycles();
            uint32_t core_r = tl_evaluate(&c->token, &policy, now);
            eval_cycles = ClockCycles() - t_cyc0;
            reasons |= core_r;
            if (c->bound_m > GRASP_WINDOW_M) {
                reasons |= TL_R_EXTRA_UNCERTAINTY;
            }
            if (reasons == 0) {
                if (c->frame_seq < g_plant.last_good_seq) {
                    reasons |= TL_R_SEQ_ROLLBACK;
                } else {
                    if (c->frame_seq > g_plant.last_good_seq) {
                        g_plant.last_good_seq = c->frame_seq;
                        if (g_plant.good_streak < DISTINCT_RECOVERY) ++g_plant.good_streak;
                    }
                    if (g_plant.good_streak < DISTINCT_RECOVERY) {
                        reasons |= TL_R_WAIT_FRAMES;
                    }
                }
            } else {
                g_plant.good_streak = 0;
            }
        } else if (c->method_id == TL_METH_HEADER_ALIGNMENT) {
            /* Conventional header-based alignment trusts header_ns, not source obs_min_ns */
            if (!c->header_valid || (now > c->header_ns && now - c->header_ns > AGE_BUDGET_NS)) {
                reasons |= TL_R_STALE;
            }
        } else {
            /* latest_pose: accepts blindly once frames arrive */
            if (!c->header_valid) reasons |= TL_R_MISSING_SOURCE;
        }

        uint32_t accepted = (reasons == 0) ? 1u : 0u;
        double old_v = g_plant.gripper_v;
        double new_v = old_v;
        uint32_t state_code = 0; /* 0=IDLE, 1=TRACK, 2=BRAKE, 3=HOLD */

        if (accepted) {
            double desired_v = clamp_d(c->belt_hat_mps + KP_GAIN * (c->target_x_m - g_plant.gripper_x),
                                       -MAX_VEL_MPS, MAX_VEL_MPS);
            double dv = clamp_d(desired_v - old_v, -MAX_ACCEL_MPS2 * dt_s, MAX_ACCEL_MPS2 * dt_s);
            new_v = old_v + dv;
            state_code = 1u;
            ++g_tier1_commits;
        } else {
            new_v = tl_stop_velocity(old_v, MAX_ACCEL_MPS2, dt_s);
            if (!isfinite(new_v)) new_v = 0.0;
            state_code = (fabs(new_v) > 1e-6) ? 2u : 3u;
            ++g_tier1_inhibits;
        }

        double err_mm_now = fabs(g_plant.gripper_x - obj_x) * 1000.0;
        double cmd_accel = fabs(new_v - old_v) / dt_s;

        /* Integrate gripper state after scoring current instant */
        g_plant.gripper_x += 0.5 * (old_v + new_v) * dt_s;
        g_plant.gripper_v = new_v;
        g_plant.last_tick_ns = now;
        ++g_tier1_evals;

        (void)TraceEvent(_NTO_TRACE_INSERTSUSEREVENT, TL_EV_GATE_EVAL,
                         (int)(uint32_t)c->seq, (int)reasons);
        if (accepted) {
            (void)TraceEvent(_NTO_TRACE_INSERTSUSEREVENT, TL_EV_GATE_COMMIT,
                             (int)(uint32_t)c->seq, (int)c->close_requested);
        } else {
            (void)TraceEvent(_NTO_TRACE_INSERTSUSEREVENT, TL_EV_GATE_INHIBIT,
                             (int)(uint32_t)c->seq, (int)reasons);
        }

        tl_evidence_rec rec;
        memset(&rec, 0, sizeof(rec));
        rec.seq = c->seq;
        rec.decision_ns = now;
        rec.capture_ns = c->capture_ns;
        rec.header_ns = c->header_ns;
        rec.pose_query_ns = c->pose_query_ns;
        rec.eval_cycles = eval_cycles;
        rec.step_dt_ns = dt_ns;
        rec.frame_seq = c->frame_seq;
        rec.scenario_id = c->scenario_id;
        rec.method_id = c->method_id;
        rec.reasons = reasons;
        rec.accepted = accepted;
        rec.state_code = state_code;
        rec.close_requested = c->close_requested;
        rec.vm_stall = vm_stall;
        rec.calib_id = c->token.calib_id;
        rec.active_calib_id = policy.expected_calib_id;
        rec.token_flags = c->token.flags;
        rec.elapsed_s = elapsed;
        rec.gripper_x_m = g_plant.gripper_x;
        rec.object_truth_x_m = obj_x;
        rec.target_x_m = c->target_x_m;
        rec.error_mm = err_mm_now;
        rec.bound_m = c->bound_m;
        ring_push(&rec);

        c->decision_ns = now;
        c->eval_cycles = eval_cycles;
        c->step_dt_ns = dt_ns;
        c->reasons = reasons;
        c->accepted = accepted;
        c->vm_stall = vm_stall;
        c->state_code = state_code;
        c->gripper_x_m = g_plant.gripper_x;
        c->gripper_v_mps = g_plant.gripper_v;
        c->object_truth_x_m = obj_x;
        c->error_mm = err_mm_now;
        c->commanded_accel_mps2 = cmd_accel;
        nbytes = sizeof(*c);
        break;
    }

    default:
        return ENOSYS;
    }

    memset(&msg->o, 0, sizeof(msg->o));
    msg->o.nbytes = (int32_t)nbytes;
    return _RESMGR_PTR(ctp, &msg->o, sizeof(msg->o) + nbytes);
}

int main(void) {
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_signal;
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);

    uint64_t zero_tol = 0;
    (void)procmgr_timer_tolerance(0, &zero_tol, NULL);

    /* Create Wait-Free SPSC POSIX shared-memory evidence ring */
    shm_unlink(TL_SHM_RING_NAME);
    int shm_fd = shm_open(TL_SHM_RING_NAME, O_CREAT | O_RDWR, 0666);
    if (shm_fd == -1) {
        perror("shm_open(" TL_SHM_RING_NAME ")");
        return EXIT_FAILURE;
    }
    if (ftruncate(shm_fd, (off_t)sizeof(tl_shm_ring)) == -1) {
        perror("ftruncate");
        close(shm_fd);
        return EXIT_FAILURE;
    }
    g_ring = mmap(NULL, sizeof(tl_shm_ring), PROT_READ | PROT_WRITE, MAP_SHARED, shm_fd, 0);
    close(shm_fd);
    if (g_ring == MAP_FAILED) {
        perror("mmap");
        return EXIT_FAILURE;
    }
    memset(g_ring, 0, sizeof(*g_ring));
    g_ring->magic = TL_MAGIC;
    g_ring->capacity = TL_RING_CAPACITY;
    g_ring->cycles_per_sec = (uint64_t)SYSPAGE_ENTRY(qtime)->cycles_per_sec;
    atomic_init(&g_ring->head, 0);
    atomic_init(&g_ring->tail, 0);
    atomic_init(&g_ring->dropped_events, 0);
    atomic_init(&g_ring->total_written, 0);

    dispatch_t *dpp = dispatch_create();
    if (!dpp) {
        perror("dispatch_create");
        return EXIT_FAILURE;
    }

    resmgr_attr_t rattr;
    memset(&rattr, 0, sizeof(rattr));
    rattr.nparts_max = 2;
    rattr.msg_max_size = 4096;

    resmgr_connect_funcs_t cfuncs;
    resmgr_io_funcs_t ifuncs;
    iofunc_attr_t attr;
    iofunc_func_init(_RESMGR_CONNECT_NFUNCS, &cfuncs, _RESMGR_IO_NFUNCS, &ifuncs);
    ifuncs.devctl = io_devctl;
    ifuncs.write = io_write;
    iofunc_attr_init(&attr, S_IFNAM | 0666, NULL, NULL);

    int id = resmgr_attach(dpp, &rattr, TL_ACTUATOR_PATH, _FTYPE_ANY, 0,
                           &cfuncs, &ifuncs, &attr);
    if (id == -1) {
        perror("resmgr_attach(" TL_ACTUATOR_PATH ")");
        return EXIT_FAILURE;
    }

    /* Least-privilege hardening after pathname & SHM initialization */
    int ab_rc = procmgr_ability(0,
        PROCMGR_ADN_ROOT | PROCMGR_AOP_DENY | PROCMGR_AID_SPAWN_SETUID,
        PROCMGR_ADN_ROOT | PROCMGR_AOP_DENY | PROCMGR_AID_REBOOT,
        PROCMGR_ADN_ROOT | PROCMGR_AOP_DENY | PROCMGR_AID_MOUNTIFS,
        PROCMGR_ADN_ROOT | PROCMGR_AOP_LOCK | PROCMGR_AID_SPAWN_SETUID,
        PROCMGR_AID_EOL);

    fprintf(stderr, "tl_actuator_rm ready: path=%s pid=%ld cps=%" PRIu64 " procmgr_ability_rc=%d\n",
            TL_ACTUATOR_PATH, (long)getpid(), g_ring->cycles_per_sec, ab_rc);

    dispatch_context_t *ctp = dispatch_context_alloc(dpp);
    if (!ctp) {
        perror("dispatch_context_alloc");
        return EXIT_FAILURE;
    }

    while (!g_stop) {
        dispatch_context_t *rc = dispatch_block(ctp);
        if (!rc) {
            if (errno == EINTR) continue;
            perror("dispatch_block");
            break;
        }
        dispatch_handler(rc);
    }

    fprintf(stderr, "tl_actuator_rm exit: evals=%" PRIu64 " commits=%" PRIu64
                    " inhibits=%" PRIu64 " legacy_writes=%" PRIu64 " ring_dropped=%" PRIu64 "\n",
            g_tier1_evals, g_tier1_commits, g_tier1_inhibits, g_legacy_writes,
            (uint64_t)atomic_load(&g_ring->dropped_events));

    (void)resmgr_detach(dpp, id, _RESMGR_DETACH_ALL);
    dispatch_context_free(ctp);
    dispatch_destroy(dpp);
    munmap(g_ring, sizeof(*g_ring));
    shm_unlink(TL_SHM_RING_NAME);
    return EXIT_SUCCESS;
}
