/* QNX 8.0 Historical Pose Resource Manager (/dev/timelens/pose).
 *
 * Demonstrates native QNX microkernel capabilities:
 *  - Resource Manager (dispatch_create / resmgr_attach / iofunc_devctl_default)
 *  - Zero-allocation fixed circular pose history buffer
 *  - Real tl_interpolate() provenance metadata paired with interpolated pose
 *  - procmgr_ability() least-privilege locking after pathspace binding
 *  - TraceEvent(_NTO_TRACE_INSERTSUSEREVENT) correlation markers
 */
#if !defined(__QNXNTO__)
#error "Build tl_pose_rm.c with QNX SDP 8.0 qcc."
#endif

#include "tl_qnx_system.h"
#include <errno.h>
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
#include <unistd.h>

#define POSE_RING_CAP 1024u

typedef struct pose_entry {
    uint64_t ts_ns;
    double   x_m;
    uint32_t calib_id;
    uint32_t session_epoch;
} pose_entry;

static pose_entry g_ring[POSE_RING_CAP];
static uint32_t   g_count = 0;
static uint32_t   g_write_idx = 0;
static uint64_t   g_interp_calls = 0;
static uint64_t   g_latest_calls = 0;
static volatile sig_atomic_t g_stop = 0;

static void on_signal(int sig) {
    (void)sig;
    g_stop = 1;
}

static const pose_entry *ring_get_oldest(uint32_t offset) {
    uint32_t oldest = (g_count < POSE_RING_CAP) ? 0u : g_write_idx;
    return &g_ring[(oldest + offset) % POSE_RING_CAP];
}

static int io_devctl(resmgr_context_t *ctp, io_devctl_t *msg, RESMGR_OCB_T *ocb) {
    int status = iofunc_devctl_default(ctp, msg, ocb);
    if (status != _RESMGR_DEFAULT) return status;

    void *data = _DEVCTL_DATA(msg->i);
    size_t nbytes = 0;

    switch (msg->i.dcmd) {
    case DCMD_TL_POSE_RESET:
        g_count = 0;
        g_write_idx = 0;
        break;

    case DCMD_TL_POSE_PUBLISH: {
        if (msg->i.nbytes < (int)sizeof(tl_pose_sample_msg)) return EINVAL;
        const tl_pose_sample_msg *s = (const tl_pose_sample_msg *)data;
        if (!isfinite(s->camera_x_m)) return EINVAL;
        g_ring[g_write_idx] = (pose_entry){
            .ts_ns = s->timestamp_ns,
            .x_m = s->camera_x_m,
            .calib_id = s->calib_id,
            .session_epoch = s->session_epoch
        };
        g_write_idx = (g_write_idx + 1u) % POSE_RING_CAP;
        if (g_count < POSE_RING_CAP) ++g_count;
        break;
    }

    case DCMD_TL_POSE_LATEST: {
        if (msg->i.nbytes < (int)sizeof(tl_pose_latest_msg)) return EINVAL;
        tl_pose_latest_msg *out = (tl_pose_latest_msg *)data;
        memset(out, 0, sizeof(*out));
        ++g_latest_calls;
        if (g_count > 0) {
            const pose_entry *e = ring_get_oldest(g_count - 1u);
            out->timestamp_ns = e->ts_ns;
            out->pose_x_m = e->x_m;
            out->found = 1;
            tl_leaf(&out->token, e->ts_ns, e->calib_id, e->session_epoch, 1, 1, 2);
        }
        nbytes = sizeof(*out);
        break;
    }

    case DCMD_TL_POSE_INTERP: {
        if (msg->i.nbytes < (int)sizeof(tl_pose_interp_msg)) return EINVAL;
        tl_pose_interp_msg *req = (tl_pose_interp_msg *)data;
        uint64_t target = req->target_ns;
        uint64_t now_ns = req->now_ns;
        uint64_t max_gap = req->max_gap_ns;
        req->found = 0;
        req->reasons = TL_R_INTERPOLATION;
        req->pose_x_m = NAN;
        req->lo_ns = 0;
        req->hi_ns = 0;
        ++g_interp_calls;

        /* Find bracketing samples lo <= target <= hi */
        if (g_count >= 2) {
            for (uint32_t i = g_count - 1u; i >= 1u; --i) {
                const pose_entry *hi = ring_get_oldest(i);
                const pose_entry *lo = ring_get_oldest(i - 1u);
                if (lo->ts_ns <= target && target <= hi->ts_ns) {
                    tl_token t_lo, t_hi;
                    tl_leaf(&t_lo, lo->ts_ns, lo->calib_id, lo->session_epoch, 1, 1, 2);
                    tl_leaf(&t_hi, hi->ts_ns, hi->calib_id, hi->session_epoch, 1, 1, 2);
                    req->lo_ns = lo->ts_ns;
                    req->hi_ns = hi->ts_ns;
                    req->reasons = tl_interpolate(&req->token, &t_lo, &t_hi,
                                                  target, now_ns, max_gap);
                    req->pose_x_m = (lo->ts_ns == hi->ts_ns)
                                    ? lo->x_m
                                    : tl_lerp(lo->x_m, hi->x_m, lo->ts_ns, hi->ts_ns, target);
                    req->found = isfinite(req->pose_x_m) ? 1u : 0u;
                    break;
                }
                if (hi->ts_ns < target) break;
            }
        }
        (void)TraceEvent(_NTO_TRACE_INSERTSUSEREVENT, TL_EV_POSE_INTERP,
                         (int)(uint32_t)g_interp_calls, (int)req->reasons);
        nbytes = sizeof(*req);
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
    ifuncs.devctl = io_devctl;
    iofunc_attr_init(&attr, S_IFNAM | 0666, NULL, NULL);

    int id = resmgr_attach(dpp, &rattr, TL_POSE_PATH, _FTYPE_ANY, 0,
                           &cfuncs, &ifuncs, &attr);
    if (id == -1) {
        perror("resmgr_attach(" TL_POSE_PATH ")");
        return EXIT_FAILURE;
    }

    /* Drop unneeded root abilities after binding pathname (least-privilege QNX 8.0) */
    int ab_rc = procmgr_ability(0,
        PROCMGR_ADN_ROOT | PROCMGR_AOP_DENY | PROCMGR_AID_SPAWN_SETUID,
        PROCMGR_ADN_ROOT | PROCMGR_AOP_DENY | PROCMGR_AID_REBOOT,
        PROCMGR_ADN_ROOT | PROCMGR_AOP_DENY | PROCMGR_AID_MOUNTIFS,
        PROCMGR_ADN_ROOT | PROCMGR_AOP_LOCK | PROCMGR_AID_SPAWN_SETUID,
        PROCMGR_AID_EOL);

    fprintf(stderr, "tl_pose_rm ready: path=%s pid=%ld procmgr_ability_rc=%d\n",
            TL_POSE_PATH, (long)getpid(), ab_rc);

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

    fprintf(stderr, "tl_pose_rm exit: interp=%" PRIu64 " latest=%" PRIu64 "\n",
            g_interp_calls, g_latest_calls);
    (void)resmgr_detach(dpp, id, _RESMGR_DETACH_ALL);
    dispatch_context_free(ctp);
    dispatch_destroy(dpp);
    return EXIT_SUCCESS;
}
