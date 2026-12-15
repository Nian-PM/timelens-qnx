/* QNX 8 native two-process integration smoke test.
 * Status at delivery: source-reviewed against official QNX 8 API docs;
 * NOT COMPILED OR RUN ON QNX in this workspace (no SDP/toolchain/target).
 * There is no physical actuator. "commit" increments an in-memory demo count.
 */
#if !defined(__QNXNTO__)
#error "Build native.c using the QNX SDP 8 toolchain; this is not a Linux shim."
#endif

#include "native_protocol.h"
#include <errno.h>
#include <inttypes.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/dispatch.h>
#include <sys/iomsg.h>
#include <sys/neutrino.h>
#include <sys/procmgr.h>
#include <sys/syspage.h>
#include <sys/trace.h>
#include <time.h>
#include <unistd.h>

_Static_assert(TLQ_TYPE > _IO_MAX, "private message overlaps system range");
_Static_assert(sizeof(tlq_header) >= sizeof(struct _pulse),
               "first MsgReceivev IOV must contain a complete pulse");
_Static_assert(_NTO_TRACE_USERFIRST + 24 <= _NTO_TRACE_USERLAST,
               "trace event range is too small");

enum { EV_RECEIVE = _NTO_TRACE_USERFIRST + 20,
       EV_DECISION, EV_CANCEL, EV_COMMIT, EV_REPLY_ERROR };
enum { MAX_CLIENTS = 16 };

static volatile sig_atomic_t stop_requested;
static uint32_t trace_errors;
static uint64_t commit_count;

typedef struct pending_request {
    int active;
    rcvid_t rcvid;
    int scoid;
    uint64_t ready_ns;
    tlq_request request;
} pending_request;

typedef struct client_seen {
    int used;
    int scoid;
    uint64_t highwater;
} client_seen;

static void on_stop(int sig) {
    (void)sig;
    stop_requested = 1;
}

static uint64_t mono_ns(void) {
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC, &t) == -1) {
        perror("clock_gettime");
        exit(EXIT_FAILURE);
    }
    return (uint64_t)t.tv_sec * UINT64_C(1000000000) + (uint64_t)t.tv_nsec;
}

static void emit_trace(int event, uint64_t request_id, uint32_t value) {
    /* This insertion does not assert that a collector captured the event. */
    if (TraceEvent(_NTO_TRACE_INSERTSUSEREVENT, event,
                   (int)(uint32_t)request_id, (int)value) == -1) {
        if (trace_errors != UINT32_MAX) ++trace_errors;
    }
}

static void send_result(rcvid_t rcvid, uint64_t id, uint32_t reasons,
                        uint64_t decision_ns, uint64_t eval_cycles,
                        uint32_t committed) {
    tlq_reply r;
    memset(&r, 0, sizeof(r));
    r.version = TLQ_VERSION;
    r.bytes = (uint32_t)sizeof(r);
    r.request_id = id;
    r.decision_ns = decision_ns;
    r.reasons = reasons;
    r.simulated_commit = committed;
    r.simulated_commit_count = commit_count;
    r.core_eval_cycles = eval_cycles;
    r.trace_errors = trace_errors;
    if (MsgReply(rcvid, EOK, &r, sizeof(r)) == -1) {
        /* A failed reply does not undo an earlier simulated commit. The client
         * must not blindly retry a physical command on an uncertain outcome. */
        emit_trace(EV_REPLY_ERROR, id, (uint32_t)errno);
    }
}

static void finish_pending(pending_request *p, const tl_policy *policy) {
    struct _msg_info info;
    uint64_t now, started, elapsed;
    uint32_t reasons, committed = 0;
    if (MsgInfo(p->rcvid, &info) == -1) {
        p->active = 0;
        return;
    }
    if (info.flags & _NTO_MI_UNBLOCK_REQ) {
        /* Use an explicit cancellation result here. MsgError(rcvid, -1) is
         * reserved for the actual unblock-pulse handler below. */
        emit_trace(EV_CANCEL, p->request.header.request_id, ECANCELED);
        (void)MsgError(p->rcvid, ECANCELED);
        p->active = 0;
        return;
    }
    /* The queued request may no longer be the most recently received message.
     * Restore the kernel's association before evaluating it. */
    if (MsgCurrent(p->rcvid) == -1) {
        (void)MsgError(p->rcvid, EIO);
        p->active = 0;
        return;
    }
    now = mono_ns();
    reasons = tlq_validate_envelope(&p->request, now);
    started = ClockCycles();
    reasons |= tl_evaluate(&p->request.token, policy, now);
    elapsed = ClockCycles() - started;
    /* Check the action's absolute expiry again after the computation. This
     * demo counts an admission decision; a real actuator must enforce its own
     * execution deadline at the physical boundary. */
    if (mono_ns() > p->request.header.expires_at_ns) reasons |= TLQ_R_EXPIRED;
    if (reasons == 0) {
        committed = 1;
        ++commit_count;
        emit_trace(EV_COMMIT, p->request.header.request_id, 1);
    }
    emit_trace(EV_DECISION, p->request.header.request_id, reasons);
    send_result(p->rcvid, p->request.header.request_id, reasons,
                 now, elapsed, committed);
    p->active = 0;
}

static int remember_request(client_seen seen[MAX_CLIENTS], int scoid,
                            uint64_t id) {
    int empty = -1;
    for (int i = 0; i < MAX_CLIENTS; ++i) {
        if (seen[i].used && seen[i].scoid == scoid) {
            if (id <= seen[i].highwater) return 1;
            seen[i].highwater = id;
            return 0;
        }
        if (!seen[i].used && empty < 0) empty = i;
    }
    if (empty < 0) return -1;
    seen[empty] = (client_seen){ 1, scoid, id };
    return 0;
}

static int run_server(uint64_t injected_delay_ns) {
    name_attach_t *attached;
    pending_request pending = {0};
    client_seen seen[MAX_CLIENTS] = {{0}};
    tl_policy policy;
    union { tlq_header header; struct _pulse pulse; } first;
    tlq_request q;
    struct _msg_info info;
    iov_t riov[3];
    struct sigaction sa;
    int result = EXIT_SUCCESS;
    tl_default_policy(&policy);
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_stop;
    sigemptyset(&sa.sa_mask);
    (void)sigaction(SIGINT, &sa, NULL);
    (void)sigaction(SIGTERM, &sa, NULL);
    attached = name_attach(NULL, TLQ_SERVICE, 0);
    if (!attached) {
        perror("name_attach (public-channel/pathspace abilities may be required)");
        return EXIT_FAILURE;
    }
    uint64_t zero_tol = 0, old_tol = 0;
    int tol_rc = procmgr_timer_tolerance(0, &zero_tol, &old_tol);
    fprintf(stderr, "TimeLens QNX smoke server, pid=%ld, chid=%d, "
                    "delay_ns=%" PRIu64 ", cycles_per_sec=%" PRIu64
                    ", prev_timer_tol_ns=%" PRIu64 ", set_zero_tol=%d\n",
            (long)getpid(), attached->chid, injected_delay_ns,
            (uint64_t)SYSPAGE_ENTRY(qtime)->cycles_per_sec,
            old_tol, tol_rc);
    fprintf(stderr, "SIMULATED COMMIT COUNTER ONLY; no hardware is controlled.\n");

    while (!stop_requested) {
        uint64_t now = mono_ns();
        uint64_t wake = now + 100 * TLQ_MS;
        if (pending.active) {
            uint64_t due = pending.ready_ns;
            /* Wake just after inclusive expiry even if injected work delay is
             * much longer. The protocol bounds expiry arithmetic above. */
            uint64_t expiry = pending.request.header.expires_at_ns + 1;
            if (expiry < due) due = expiry;
            if (now >= due) {
                finish_pending(&pending, &policy);
                continue;
            }
            if (due < wake) wake = due;
        }
        memset(&q, 0, sizeof(q));
        memset(&first, 0, sizeof(first));
        SETIOV(&riov[0], &first, sizeof(tlq_header));
        SETIOV(&riov[1], &q.token, sizeof(q.token));
        SETIOV(&riov[2], &q.command, sizeof(q.command));
        if (TimerTimeout(CLOCK_MONOTONIC,
                         TIMER_ABSTIME | _NTO_TIMEOUT_RECEIVE,
                         NULL, &wake, NULL) == -1) {
            perror("TimerTimeout receive");
            result = EXIT_FAILURE;
            break;
        }
        /* Do not insert another kernel call between TimerTimeout and Receive. */
        rcvid_t rcvid = MsgReceivev(attached->chid, riov, 3, &info);
        if (rcvid == (rcvid_t)-1) {
            if (errno == ETIMEDOUT || errno == EINTR) continue;
            perror("MsgReceivev");
            result = EXIT_FAILURE;
            break;
        }
        if (rcvid == 0) {
            if (first.pulse.code == _PULSE_CODE_DISCONNECT) {
                if (pending.active && pending.scoid == first.pulse.scoid)
                    pending.active = 0;
                for (int i = 0; i < MAX_CLIENTS; ++i)
                    if (seen[i].used && seen[i].scoid == first.pulse.scoid)
                        seen[i].used = 0;
                (void)ConnectDetach(first.pulse.scoid);
            } else if (first.pulse.code == _PULSE_CODE_UNBLOCK) {
                /* QNX 8 rcvid_t must not be truncated to int/sival_int. */
                rcvid_t cancelled = (rcvid_t)first.pulse.value.sival_long;
                struct _msg_info current;
                if (pending.active && pending.rcvid == cancelled &&
                    MsgInfo(cancelled, &current) != -1 &&
                    (current.flags & _NTO_MI_UNBLOCK_REQ)) {
                    emit_trace(EV_CANCEL, pending.request.header.request_id, 0);
                    pending.active = 0;
                    (void)MsgError(cancelled, -1);
                }
            }
            continue; /* Never reply to the pulse itself. */
        }
        if (info.msglen < (ssize_t)sizeof(uint16_t)) {
            (void)MsgError(rcvid, EBADMSG);
            continue;
        }
        if (first.header.type == _IO_CONNECT) {
            /* QNX naming configurations may send an open/connect handshake.
             * It has a system header, not our 136-byte application envelope.
             * Reply before the generic system-message/length rejection. This
             * only acknowledges discovery; it never stages an action.
             */
            if (info.srcmsglen < (ssize_t)sizeof(struct _io_connect) ||
                info.msglen < (ssize_t)sizeof(struct _io_connect)) {
                (void)MsgError(rcvid, EBADMSG);
            } else {
                (void)MsgReply(rcvid, EOK, NULL, 0);
            }
            continue;
        }
        if (first.header.type <= _IO_MAX) {
            (void)MsgError(rcvid, ENOSYS);
            continue;
        }
        if (info.srcmsglen != (ssize_t)sizeof(q) ||
            info.msglen != (ssize_t)sizeof(q) ||
            info.dstmsglen < (ssize_t)sizeof(tlq_reply)) {
            (void)MsgError(rcvid, EBADMSG);
            continue;
        }
        q.header = first.header;
        now = mono_ns();
        uint32_t reasons = tlq_validate_envelope(&q, now);
        if (reasons) {
            send_result(rcvid, q.header.request_id, reasons, now, 0, 0);
            continue;
        }
        if (pending.active) {
            (void)MsgError(rcvid, EBUSY);
            continue;
        }
        int remembered = remember_request(seen, info.scoid, q.header.request_id);
        if (remembered == 1) {
            send_result(rcvid, q.header.request_id, TLQ_R_REPLAY, now, 0, 0);
            continue;
        }
        if (remembered == -1) {
            (void)MsgError(rcvid, ENOSPC);
            continue;
        }
        pending.active = 1;
        pending.rcvid = rcvid;
        pending.scoid = info.scoid;
        pending.request = q;
        pending.ready_ns = now + injected_delay_ns;
        if (q.header.execute_at_ns > pending.ready_ns)
            pending.ready_ns = q.header.execute_at_ns;
        emit_trace(EV_RECEIVE, q.header.request_id, 0);
    }
    if (pending.active) (void)MsgError(pending.rcvid, ECANCELED);
    (void)name_detach(attached, 0);
    fprintf(stderr, "simulated_commit_count=%" PRIu64 ", trace_errors=%" PRIu32 "\n",
            commit_count, trace_errors);
    return result;
}

static int send_case(int coid, const char *name, uint64_t id,
                      int replay, int expect_error) {
    tlq_request q;
    tlq_reply reply;
    iov_t siov[3], riov;
    uint64_t now = mono_ns(), rpc_deadline;
    if (tlq_make_case(&q, name, now, id)) return EXIT_FAILURE;
    rpc_deadline = now + ((!strcmp(name, "cancel") ? 2 : 100) * TLQ_MS);
    memset(&reply, 0, sizeof(reply));
    SETIOV(&siov[0], &q.header, sizeof(q.header));
    SETIOV(&siov[1], &q.token, sizeof(q.token));
    SETIOV(&siov[2], &q.command, sizeof(q.command));
    SETIOV(&riov, &reply, sizeof(reply));
    if (TimerTimeout(CLOCK_MONOTONIC,
                     TIMER_ABSTIME | _NTO_TIMEOUT_SEND | _NTO_TIMEOUT_REPLY,
                     NULL, &rpc_deadline, NULL) == -1) {
        perror("TimerTimeout send");
        return EXIT_FAILURE;
    }
    /* In particular, no TraceEvent or ClockCycles/clock_gettime call here. */
    long status = MsgSendv(coid, siov, 3, &riov, 1);
    if (status == -1) {
        int err = errno;
        printf("{\"case\":\"%s\",\"request_id\":%" PRIu64
               ",\"transport_errno\":%d,\"outcome\":\"no_reply\"}\n", name, id, err);
        return expect_error && (err == ETIMEDOUT || err == ECANCELED)
               ? EXIT_SUCCESS : EXIT_FAILURE;
    }
    if (status != 0 || reply.version != TLQ_VERSION ||
        reply.bytes != sizeof(reply) || reply.request_id != id) {
        fprintf(stderr, "invalid reply\n");
        return EXIT_FAILURE;
    }
    printf("{\"case\":\"%s\",\"request_id\":%" PRIu64
           ",\"reasons\":%" PRIu32 ",\"simulated_commit\":%" PRIu32
           ",\"simulated_commit_count\":%" PRIu64 ",\"decision_ns\":%" PRIu64
           ",\"core_eval_cycles\":%" PRIu64 ",\"trace_errors\":%" PRIu32 "}\n",
           replay ? "replay" : name, id, reply.reasons, reply.simulated_commit,
           reply.simulated_commit_count, reply.decision_ns, reply.core_eval_cycles,
           reply.trace_errors);
    if (expect_error) return EXIT_FAILURE;
    if (replay) return (reply.reasons & TLQ_R_REPLAY) && !reply.simulated_commit
                       ? EXIT_SUCCESS : EXIT_FAILURE;
    if (!strcmp(name, "healthy")) return reply.reasons == 0 && reply.simulated_commit
                                   ? EXIT_SUCCESS : EXIT_FAILURE;
    uint32_t expected = !strcmp(name, "stale") ? TL_R_STALE :
        !strcmp(name, "skew") ? TL_R_ALIGNMENT :
        !strcmp(name, "calibration") ? TL_R_CALIB :
        !strcmp(name, "unverified") ? TL_R_UNVERIFIED :
        !strcmp(name, "expired") ? TLQ_R_EXPIRED :
        !strcmp(name, "future") ? TLQ_R_ENVELOPE : TLQ_R_COMMAND;
    return (reply.reasons & expected) && !reply.simulated_commit
           ? EXIT_SUCCESS : EXIT_FAILURE;
}

static int run_client(const char *name) {
    int coid = name_open(TLQ_SERVICE, 0);
    int result = EXIT_SUCCESS;
    if (coid == -1) {
        perror("name_open");
        return EXIT_FAILURE;
    }
    if (!strcmp(name, "suite")) {
        const char *cases[] = { "healthy", "stale", "skew", "calibration",
            "unverified", "expired", "future", "nan" };
        for (size_t i = 0; i < sizeof(cases)/sizeof(cases[0]); ++i) {
            if (send_case(coid, cases[i], i + 1, 0, 0)) result = EXIT_FAILURE;
        }
        /* Fresh contents with an already consumed ID test replay separately
         * from expiry. Retries are rejected within this connection/session. */
        if (send_case(coid, "healthy", 1, 1, 0)) result = EXIT_FAILURE;
        if (send_case(coid, "cancel", 9, 0, 1)) result = EXIT_FAILURE;
    } else {
        result = send_case(coid, name, 1, 0, !strcmp(name, "cancel"));
    }
    (void)name_close(coid);
    return result;
}

int main(int argc, char **argv) {
    if (argc >= 2 && !strcmp(argv[1], "--server")) {
        uint64_t delay = 0;
        if (argc > 3) return EXIT_FAILURE;
        if (argc == 3) {
            char *end;
            errno = 0;
            unsigned long value = strtoul(argv[2], &end, 10);
            if (errno || *end || end == argv[2] || value > 1000) return EXIT_FAILURE;
            delay = (uint64_t)value * TLQ_MS;
        }
        return run_server(delay);
    }
    if (argc == 3 && !strcmp(argv[1], "--client")) return run_client(argv[2]);
    fprintf(stderr, "usage: %s --server [injected_delay_ms]\n"
                    "       %s --client suite|healthy|stale|skew|calibration|"
                    "unverified|expired|future|nan|cancel\n", argv[0], argv[0]);
    return EXIT_FAILURE;
}
