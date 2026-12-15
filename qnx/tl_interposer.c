/* QNX 8.0 Tier-0 Transparent Pathspace Interposer (_RESMGR_FLAG_BEFORE).
 *
 * Mounts directly IN FRONT OF /dev/timelens/actuator in QNX's pathname space
 * without modifying or recompiling legacy POSIX actuator clients.
 *
 * Honest scope boundary:
 *  - Protects unmodified legacy POSIX binaries (identical binary SHA-256)
 *    against NaN commands, velocity overspeed (>1.5 m/s), slew-rate spikes
 *    (>4.0 m/s^2), and stale/frozen command heartbeats (>60 ms gap).
 *  - Explicitly labels every decision as TIER0_IO_ENVELOPE_ONLY with
 *    internal_compute_verified=false: a black-box I/O wrapper cannot observe
 *    internal cache retimestamping or calibration split-brain inside a legacy
 *    process. Full semantic provenance requires Tier-1 TimeLens tokens.
 */
#if !defined(__QNXNTO__)
#error "Build tl_interposer.c with QNX SDP 8.0 qcc."
#endif

#include "tl_qnx_system.h"
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <math.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/dispatch.h>
#include <sys/iofunc.h>
#include <sys/neutrino.h>
#include <sys/procmgr.h>
#include <sys/resmgr.h>
#include <sys/trace.h>
#include <time.h>
#include <unistd.h>

#define TIER0_MAX_VEL_MPS     1.5
#define TIER0_MAX_ACCEL_MPS2  4.0
#define TIER0_MAX_HB_GAP_NS   (60 * TL_MS_NS)

static volatile sig_atomic_t g_stop = 0;
static int g_lower_fd = -1;
static double g_last_safe_v = 0.0;
static uint64_t g_last_write_ns = 0;
static uint64_t g_intercept_count = 0;
static uint64_t g_clamped_count = 0;
static uint64_t g_blocked_count = 0;

static void on_signal(int sig) {
    (void)sig;
    g_stop = 1;
}

static uint64_t mono_ns(void) {
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC, &t) == -1) exit(EXIT_FAILURE);
    return (uint64_t)t.tv_sec * UINT64_C(1000000000) + (uint64_t)t.tv_nsec;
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

    struct _msg_info minfo;
    pid_t caller_pid = -1;
    int caller_tid = -1;
    if (MsgInfo(ctp->rcvid, &minfo) != -1) {
        caller_pid = minfo.pid;
        caller_tid = minfo.tid;
    }

    uint64_t now = mono_ns();
    uint64_t gap_ns = (g_last_write_ns > 0 && now > g_last_write_ns)
                      ? (now - g_last_write_ns) : (10 * TL_MS_NS);
    double dt_s = (double)gap_ns / 1e9;
    if (dt_s < 0.002) dt_s = 0.002;
    if (dt_s > 0.050) dt_s = 0.050;

    uint32_t flags = TL_TIER0_OK;
    double raw_v = cmd.velocity_mps;
    double out_v = raw_v;
    uint32_t out_close = cmd.close_gripper;
    const char *action = "FORWARD_PASS";

    if (cmd.magic != TL_LEGACY_MAGIC) {
        flags |= TL_TIER0_BAD_MAGIC;
    }
    if (!isfinite(raw_v)) {
        flags |= TL_TIER0_NAN;
    }
    if (g_last_write_ns > 0 && gap_ns > TIER0_MAX_HB_GAP_NS) {
        flags |= TL_TIER0_STALE_HB;
    }

    if (flags & (TL_TIER0_BAD_MAGIC | TL_TIER0_NAN | TL_TIER0_STALE_HB)) {
        out_v = tl_stop_velocity(g_last_safe_v, TIER0_MAX_ACCEL_MPS2, dt_s);
        if (!isfinite(out_v)) out_v = 0.0;
        out_close = 0;
        action = "SAFE_BRAKE_INHIBIT";
    } else {
        if (fabs(out_v) > TIER0_MAX_VEL_MPS) {
            flags |= TL_TIER0_VEL_CLAMP;
            out_v = copysign(TIER0_MAX_VEL_MPS, out_v);
        }
        double max_dv = TIER0_MAX_ACCEL_MPS2 * dt_s;
        if (fabs(out_v - g_last_safe_v) > max_dv + 1e-9) {
            flags |= TL_TIER0_SLEW_CLAMP;
            out_v = g_last_safe_v + copysign(max_dv, out_v - g_last_safe_v);
        }
        if (flags != TL_TIER0_OK) {
            out_close = 0;
            action = "ENVELOPE_CLAMPED";
        }
    }

    /* Forward sanitized command to real underlying /dev/timelens/actuator FIRST.
     * Never acknowledge or advance delivered-velocity state if downstream fails. */
    tl_legacy_cmd safe_cmd = cmd;
    safe_cmd.velocity_mps = out_v;
    safe_cmd.close_gripper = out_close;
    ssize_t wr = write(g_lower_fd, &safe_cmd, sizeof(safe_cmd));
    if (wr != (ssize_t)sizeof(safe_cmd)) {
        int err = (wr == -1) ? errno : EIO;
        fprintf(stderr, "tl_interposer downstream write failed: seq=%" PRIu64 " rc=%zd errno=%d\n",
                cmd.seq, wr, err);
        return err;
    }

    g_last_safe_v = out_v;
    g_last_write_ns = now;
    ++g_intercept_count;
    if (flags & (TL_TIER0_BAD_MAGIC | TL_TIER0_NAN | TL_TIER0_STALE_HB)) ++g_blocked_count;
    else if (flags != TL_TIER0_OK) ++g_clamped_count;

    (void)TraceEvent(_NTO_TRACE_INSERTSUSEREVENT, TL_EV_TIER0_INTERCEPT,
                     (int)caller_pid, (int)flags);

    /* Emit structured JSONL receipt to stdout */
    if (isfinite(raw_v)) {
        printf("{\"seq\":%" PRIu64 ",\"caller_pid\":%ld,\"caller_tid\":%d,"
               "\"now_ns\":%" PRIu64 ",\"gap_ms\":%.2f,\"raw_vel_mps\":%.4f,"
               "\"out_vel_mps\":%.4f,\"raw_close\":%" PRIu32 ",\"out_close\":%" PRIu32 ","
               "\"envelope_flags\":%" PRIu32 ",\"action\":\"%s\","
               "\"provenance_tier\":\"TIER0_IO_ENVELOPE_ONLY\","
               "\"internal_compute_verified\":false}\n",
               cmd.seq, (long)caller_pid, caller_tid, now, (double)gap_ns / 1e6,
               raw_v, out_v, cmd.close_gripper, out_close, flags, action);
    } else {
        printf("{\"seq\":%" PRIu64 ",\"caller_pid\":%ld,\"caller_tid\":%d,"
               "\"now_ns\":%" PRIu64 ",\"gap_ms\":%.2f,\"raw_vel_mps\":null,"
               "\"out_vel_mps\":%.4f,\"raw_close\":%" PRIu32 ",\"out_close\":%" PRIu32 ","
               "\"envelope_flags\":%" PRIu32 ",\"action\":\"%s\","
               "\"provenance_tier\":\"TIER0_IO_ENVELOPE_ONLY\","
               "\"internal_compute_verified\":false}\n",
               cmd.seq, (long)caller_pid, caller_tid, now, (double)gap_ns / 1e6,
               out_v, cmd.close_gripper, out_close, flags, action);
    }
    fflush(stdout);

    _IO_SET_WRITE_NBYTES(ctp, (int64_t)nbytes);
    return _RESMGR_NPARTS(0);
}

int main(void) {
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_signal;
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);

    /* Open the underlying real /dev/timelens/actuator BEFORE attaching BEFORE it */
    g_lower_fd = open(TL_ACTUATOR_PATH, O_RDWR);
    if (g_lower_fd == -1) {
        perror("open underlying " TL_ACTUATOR_PATH);
        return EXIT_FAILURE;
    }

    dispatch_t *dpp = dispatch_create();
    if (!dpp) {
        perror("dispatch_create");
        return EXIT_FAILURE;
    }

    resmgr_attr_t rattr;
    memset(&rattr, 0, sizeof(rattr));
    rattr.nparts_max = 2;
    rattr.msg_max_size = 2048;

    resmgr_connect_funcs_t cfuncs;
    resmgr_io_funcs_t ifuncs;
    iofunc_attr_t attr;
    iofunc_func_init(_RESMGR_CONNECT_NFUNCS, &cfuncs, _RESMGR_IO_NFUNCS, &ifuncs);
    ifuncs.write = io_write;
    iofunc_attr_init(&attr, S_IFNAM | 0666, NULL, NULL);

    /* QNX-exclusive microkernel pathspace interposition: _RESMGR_FLAG_BEFORE */
    int id = resmgr_attach(dpp, &rattr, TL_ACTUATOR_PATH, _FTYPE_ANY,
                           _RESMGR_FLAG_BEFORE, &cfuncs, &ifuncs, &attr);
    if (id == -1) {
        perror("resmgr_attach(_RESMGR_FLAG_BEFORE)");
        return EXIT_FAILURE;
    }

    int ab_rc = procmgr_ability(0,
        PROCMGR_ADN_ROOT | PROCMGR_AOP_DENY | PROCMGR_AID_SPAWN_SETUID,
        PROCMGR_ADN_ROOT | PROCMGR_AOP_DENY | PROCMGR_AID_REBOOT,
        PROCMGR_ADN_ROOT | PROCMGR_AOP_LOCK | PROCMGR_AID_SPAWN_SETUID,
        PROCMGR_AID_EOL);

    fprintf(stderr, "tl_interposer attached with _RESMGR_FLAG_BEFORE in front of %s "
                    "(pid=%ld lower_fd=%d procmgr_ability_rc=%d)\n",
            TL_ACTUATOR_PATH, (long)getpid(), g_lower_fd, ab_rc);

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

    fprintf(stderr, "tl_interposer exit: total=%" PRIu64 " clamped=%" PRIu64 " blocked=%" PRIu64 "\n",
            g_intercept_count, g_clamped_count, g_blocked_count);
    (void)resmgr_detach(dpp, id, _RESMGR_DETACH_ALL);
    dispatch_context_free(ctp);
    dispatch_destroy(dpp);
    close(g_lower_fd);
    return EXIT_SUCCESS;
}
