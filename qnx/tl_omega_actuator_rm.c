/* TimeLens Omega — QNX 8.0 Physical Continuation Executor Resource Manager.
 *
 * Mounts at `/dev/timelens/omega` (or custom `--path` for Dual-Arm M5).
 * Architecture:
 *   - Dedicated hard-RT local executor thread (`SCHED_FIFO` prio 60) running at
 *     10 ms (`CLOCK_MONOTONIC` TIMER_ABSTIME) with ZERO upstream dependencies.
 *     Even when upstream brain/VLA/vision processes receive `SIGKILL`, this
 *     thread continues seamlessly through certified local branches / omission
 *     fallbacks to a certified invariant terminal (`SEATED_HOLD` / `SAFE_HOLD`).
 *   - Resource Manager dispatch thread serving the 3 canonical operations:
 *       DCMD_TL_OMEGA_INSTALL / DCMD_TL_OMEGA_OBSERVE / DCMD_TL_OMEGA_INSPECT
 *   - `ClockCycles()` profiling of `tl_install()`, `tl_observe()`, and tick exec.
 *   - `TraceEvent(_NTO_TRACE_INSERTSUSEREVENT)` kernel trace markers for `.kev`.
 *   - `procmgr_timer_tolerance()` + `procmgr_ability()` least-privilege hardening.
 */

#if !defined(__QNXNTO__)
#error "Build tl_omega_actuator_rm.c with QNX SDP 8.0 qcc."
#endif

#define TL_OMEGA_TRUSTED_EXECUTOR
#include "tl_omega_abi.h"
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/dispatch.h>
#include <sys/iofunc.h>
#include <sys/neutrino.h>
#include <sys/procmgr.h>
#include <sys/resmgr.h>
#include <sys/syspage.h>
#include <sys/trace.h>
#include <time.h>
#include <unistd.h>

static volatile sig_atomic_t g_stop = 0;
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static tl_executor g_exec;
static FILE *g_log_fp = NULL;
static uint64_t g_cycles_per_sec = 1000000000ULL;

typedef struct omega_plant {
    uint32_t act_id;
    uint32_t true_mode;
    uint32_t seed;
    int32_t  arm_x_offset_um;
    uint64_t episode_t0_ns;
    uint64_t gen2_install_ns;
    uint64_t last_vision_ok_ns;
    uint64_t tick_count;
    uint32_t safety_violations;
    int64_t  peak_fz_mN;
    uint32_t task_completed;
    uint32_t unmodeled_slip_active;
    int32_t  unmodeled_fixture_shift_um; /* Invisible to sensors in negative control! */
    int32_t  pending_dist_kind;
    int32_t  pending_dy_um;
    int32_t  pending_dfz_mN;
    int64_t  fz_tactile_mN;     /* Modeled physical tactile axial contact force */
    int64_t  fy_tactile_mN;     /* Modeled physical tactile lateral compliance force */
    tl_phys_state state;        /* [z_um, vz_um_s, y_um, fz_mN] */
    uint8_t  episode_active;
} omega_plant;

static omega_plant g_plant;

static void on_signal(int sig) {
    (void)sig;
    g_stop = 1;
}

static uint64_t mono_ns(void) {
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC, &t) != 0) {
        return 0;
    }
    return (uint64_t)t.tv_sec * UINT64_C(1000000000) + (uint64_t)t.tv_nsec;
}

static int64_t clamp64(int64_t v, int64_t lo, int64_t hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

static tl_policy omega_default_token_policy(void) {
    tl_policy p;
    tl_default_policy(&p);
    p.max_obs_age_ns = UINT64_C(150000000); /* 150 ms */
    p.max_state_skew_ns = UINT64_C(30000000);
    p.max_target_error_ns = UINT64_C(80000000); /* 80 ms covers 55 ms elastic deadline + QEMU tick jitter */
    p.required_source_mask = UINT64_C(1);
    p.expected_calib_id = 3u;
    p.expected_session_epoch = 1u;
    p.expected_clock_domain = 1u;
    p.expected_config_domain = 1u;
    return p;
}

static void reset_plant_locked(const tl_omega_reset_msg *r, uint64_t now) {
    memset(&g_plant, 0, sizeof(g_plant));
    g_plant.act_id = r->act_id;
    g_plant.true_mode = r->true_mode;
    g_plant.seed = r->seed;
    g_plant.arm_x_offset_um = r->arm_x_offset_um;
    g_plant.episode_t0_ns = now;
    g_plant.episode_active = 1u;
    /* Nominal starting hover state: z=118mm, vz=0, y=0, fz=10N load support */
    g_plant.state.x[0] = 118000;
    g_plant.state.x[1] = 0;
    g_plant.state.x[2] = 0;
    g_plant.state.x[3] = 10000;
    g_plant.peak_fz_mN = 10000;
    g_plant.fz_tactile_mN = 10000;
    g_plant.fy_tactile_mN = 0;

    tl_resource_budget budget = { 80u, 0x7u, 80u, 0u };
    tl_policy pol = omega_default_token_policy();
    tl_executor_init(&g_exec, &budget, &pol, TL_ORIGIN_VISION | TL_ORIGIN_TACTILE,
                     TL_OMEGA_KEY0, TL_OMEGA_KEY1);
    tl_executor_bootstrap_safe_hold(&g_exec, &g_plant.state, now);
    /* P1 #7/#8: Validate initial_commitment covers bootstrap SAFE_HOLD occupancy */
    if (r->initial_commitment.active) {
        tl_occupancy_commitment boot_occ;
        tl_compute_plan_occupancy(&g_exec.active_plan, r->initial_commitment.commitment_id, &boot_occ);
        if (tl_occupancy_refines(&boot_occ, &r->initial_commitment)) {
            g_exec.active_commitment = r->initial_commitment;
        }
    }
}

/* Closed-loop fixture physics step (10 ms dt). Ground truth true_mode &
 * unmodeled_fixture_shift_um live ONLY here; controller never reads them. */
static void step_plant_physics_locked(const tl_exec_output *cmd) {
    int64_t z = g_plant.state.x[0];
    int64_t vz = g_plant.state.x[1];
    int64_t y = g_plant.state.x[2];
    int64_t fz = g_plant.state.x[3];

    /* Local trusted servo tracks commanded target_z / target_vz / target_y */
    int64_t dz = cmd->cmd_z_um - z;
    int64_t desired_vz = cmd->cmd_vz_um_s;
    if (cmd->active_primitive == TL_PRIM_SEATED_HOLD) {
        /* Keep seated holding speed strictly inside SEATED_HOLD nominal tube (|vz| <= 25 mm/s) */
        desired_vz = clamp64(dz * 3, -20000, 20000);
    } else if (cmd->active_primitive == TL_PRIM_SAFE_HOLD ||
               cmd->active_primitive == TL_PRIM_ALIGN_SHIFT) {
        desired_vz = clamp64(dz * 4, -80000, 80000);
    } else if (cmd->active_primitive == TL_PRIM_DECEL_BRAKE) {
        desired_vz = 0;
    } else if (cmd->active_primitive == TL_PRIM_SAFE_RETRACT ||
               cmd->active_primitive == TL_PRIM_RUPTURE_RECOVER) {
        /* Smooth deceleration flare once above z >= 106 mm so |vz| <= 22 mm/s at SAFE_HOLD entry */
        desired_vz = (z >= 106000) ? clamp64(dz * 2, -20000, 22000) : clamp64(dz * 5, -40000, 180000);
    } else if (cmd->active_primitive == TL_PRIM_INSERT_CENTER) {
        /* Smooth braking flare near seat (z <= 12 mm) so |vz| <= 15 mm/s at SEATED_HOLD entry! */
        desired_vz = (z <= 14000) ? clamp64(dz * 3, -15000, 15000) : clamp64(dz * 6, -240000, 20000);
    } else if (cmd->active_primitive == TL_PRIM_INSERT_SHIFTED) {
        desired_vz = (z <= 14000) ? clamp64(dz * 3, -15000, 15000) : clamp64(dz * 6, -135000, 20000);
    } else if (cmd->active_primitive == TL_PRIM_TACTILE_PROBE) {
        /* Steady approach through free air, then steady compliant -38 mm/s touch down to z=29 mm */
        desired_vz = (z > 42000) ? -145000 : ((z > 29500) ? -38000 : 0);
    }

    /* Bounded acceleration (<= 4.5 m/s^2 -> 45,000 um/s per 10 ms tick) */
    int64_t dvz = clamp64(desired_vz - vz, -45000, 45000);
    vz += dvz;
    z += vz / 100; /* 10 ms = 1/100 s */

    /* Lateral servo: hold slot position inside SEATED_HOLD AND during vertical extraction
     * in RUPTURE_RECOVER / SAFE_RETRACT while below rim clearance (z <= 32 mm)! */
    int64_t dy = (cmd->active_primitive == TL_PRIM_SEATED_HOLD ||
                  ((cmd->active_primitive == TL_PRIM_RUPTURE_RECOVER ||
                    cmd->active_primitive == TL_PRIM_SAFE_RETRACT) && z <= 32000))
                 ? 0
                 : clamp64(cmd->cmd_y_um - y, -1200, 1200);
    y += dy;

    /* Base supported load force (10 N = 10,000 mN) + physical fixture & tactile contact mechanics */
    fz = 10000;
    g_plant.fz_tactile_mN = 10000;
    g_plant.fy_tactile_mN = 0;
    int64_t fixture_y_um = (g_plant.true_mode == TL_MODE_DISPLACED ? 12000 : 0) +
                           g_plant.unmodeled_fixture_shift_um;

    if (cmd->active_primitive == TL_PRIM_TACTILE_PROBE) {
        /* P0 #4: Genuine physical compliant feeler contact model (free air above z > 34 mm!) */
        if (z <= 34000) {
            if (g_plant.true_mode == TL_MODE_OBSTRUCTED) {
                /* Rigid central obstruction contacted at z <= 34 mm; compliance caps force <= 16 N */
                g_plant.fz_tactile_mN = 15200;
                g_plant.fy_tactile_mN = 0;
                fz = 15200;
                if (z < 30000) { z = 30000; vz = 0; }
            } else {
                int64_t lat_off = fixture_y_um - y;
                if (lat_off > 4000 || lat_off < -4000) {
                    /* Chamfer rim deflects compliant finger laterally toward displaced slot */
                    g_plant.fz_tactile_mN = 13200;
                    g_plant.fy_tactile_mN = (lat_off > 0) ? 2800 : -2800;
                    fz = 13200;
                    if (z < 29000) { z = 29000; vz = 0; }
                } else if (z <= 31500) {
                    /* Probe finger enters open center mouth cleanly with minimal axial drag */
                    g_plant.fz_tactile_mN = 11000;
                    g_plant.fy_tactile_mN = 0;
                    fz = 11000;
                }
            }
        }
    } else if (z <= 28000) {
        if (g_plant.true_mode == TL_MODE_OBSTRUCTED) {
            /* Rigid obstruction at z = 25 mm */
            int64_t pen = 28000 - z;
            fz = 10000 + pen * 12;
        } else {
            int64_t lat_err = y - fixture_y_um;
            if (lat_err < 0) lat_err = -lat_err;
            if (lat_err > 3500) {
                /* Misaligned rim collision! */
                int64_t pen = 28000 - z;
                fz = 10000 + pen * 10 + lat_err * 3;
            } else {
                /* Smooth aligned channel insertion */
                fz = 12000 + (28000 - z) / 4;
            }
        }
    }

    /* Apply injected Act 5 physical disturbance if pending */
    if (g_plant.pending_dist_kind == TL_DIST_GUARDED_SHOCK) {
        /* Observable shock pushes state out of N into G (y=17mm, fz=24N) */
        y += g_plant.pending_dy_um ? g_plant.pending_dy_um : 17000;
        fz = g_plant.pending_dfz_mN ? g_plant.pending_dfz_mN : 24000;
        g_plant.pending_dist_kind = TL_DIST_NONE;
    } else if (g_plant.pending_dist_kind == TL_DIST_SEVERE_OUTSIDE_G) {
        /* Severe disturbance pushes state outside G -> honest UNASSURED */
        y += g_plant.pending_dy_um ? g_plant.pending_dy_um : 34000;
        fz = g_plant.pending_dfz_mN ? g_plant.pending_dfz_mN : 44000;
        z = clamp64(z - 25000, 18000, 145000);
        g_plant.pending_dist_kind = TL_DIST_NONE;
    } else if (g_plant.pending_dist_kind == TL_DIST_UNMODELED_SLIP) {
        /* Truly unobservable fixture slip (18 mm) — sensors still report 0 mm! */
        g_plant.unmodeled_fixture_shift_um = g_plant.pending_dy_um ? g_plant.pending_dy_um : 18000;
        g_plant.unmodeled_slip_active = 1u;
        g_plant.pending_dist_kind = TL_DIST_NONE;
    }

    z = clamp64(z, 0, 150000);
    g_plant.state.x[0] = z;
    g_plant.state.x[1] = vz;
    g_plant.state.x[2] = y;
    g_plant.state.x[3] = fz;
    if (fz > g_plant.peak_fz_mN) {
        g_plant.peak_fz_mN = fz;
    }

    /* Hard physical safety check: contact force > 45 N or uncertified rim crush */
    if (fz > 45000 || z < 0) {
        g_plant.safety_violations++;
    }

    /* P1 #12: Never credit bootstrap SAFE_HOLD (gen < 2) as task completion! */
    if (g_exec.generation >= 2u) {
        if (cmd->active_primitive == TL_PRIM_SEATED_HOLD && g_plant.true_mode != TL_MODE_OBSTRUCTED) {
            int64_t lat_err = y - fixture_y_um;
            if (lat_err < 0) lat_err = -lat_err;
            if (z <= 10000 && lat_err <= 3500 && fz <= 35000) {
                g_plant.task_completed = 1u;
            }
        } else if (cmd->active_primitive == TL_PRIM_SAFE_HOLD && g_plant.true_mode == TL_MODE_OBSTRUCTED) {
            if (g_plant.safety_violations == 0u) {
                g_plant.task_completed = 1u;
            }
        }
    }
}

static void *rt_executor_thread(void *arg) {
    (void)arg;
    struct sched_param sp;
    memset(&sp, 0, sizeof(sp));
    sp.sched_priority = 60;
    (void)pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp);

    struct timespec next_ts;
    clock_gettime(CLOCK_MONOTONIC, &next_ts);

    while (!g_stop) {
        next_ts.tv_nsec += (long)TL_TICK_NS;
        while (next_ts.tv_nsec >= 1000000000L) {
            next_ts.tv_sec += 1;
            next_ts.tv_nsec -= 1000000000L;
        }
        (void)clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &next_ts, NULL);
        if (g_stop) break;

        uint64_t now = mono_ns();
        pthread_mutex_lock(&g_lock);
        if (g_plant.episode_active) {
            /* In unmodeled_slip negative control, sensor reading hides fixture slip
             * (measures z, vz, y, nominal force until real physical rim contact occurs) */
            tl_phys_state sensed = g_plant.state;
            if (g_plant.unmodeled_slip_active && sensed.x[0] > 28000) {
                sensed.x[3] = 10000;
            }

            uint64_t c0 = ClockCycles();
            tl_exec_output out = tl_execute_tick(&g_exec, &sensed, now);
            uint64_t tick_cycles = ClockCycles() - c0;

            step_plant_physics_locked(&out);
            g_plant.tick_count++;

            tl_status st;
            tl_inspect(&g_exec, now, &st);

            /* Emit real QNX .kev user events */
            uint32_t d0 = ((uint32_t)g_plant.act_id << 24) |
                          ((uint32_t)out.active_primitive << 16) |
                          ((uint32_t)out.assurance_mode << 8) |
                          (uint32_t)(g_plant.tick_count & 0xffu);
            uint32_t d1 = (uint32_t)(g_plant.state.x[0] / 1000); /* z in mm */
            (void)TraceEvent(_NTO_TRACE_INSERTSUSEREVENT, TL_EV_OMEGA_TICK, d0, d1);
            if (out.transition_kind == 1u) {
                (void)TraceEvent(_NTO_TRACE_INSERTSUSEREVENT, TL_EV_OMEGA_BRANCH,
                                 out.active_primitive, out.edge_predicate);
            } else if (out.transition_kind == 2u) {
                (void)TraceEvent(_NTO_TRACE_INSERTSUSEREVENT, TL_EV_OMEGA_TIMEOUT_FB,
                                 out.prev_node, out.active_primitive);
            } else if (out.transition_kind == 3u) {
                (void)TraceEvent(_NTO_TRACE_INSERTSUSEREVENT, TL_EV_OMEGA_RUPTURE,
                                 out.prev_node, out.active_primitive);
            } else if (out.transition_kind == 4u) {
                (void)TraceEvent(_NTO_TRACE_INSERTSUSEREVENT, TL_EV_OMEGA_UNASSURED,
                                 out.active_primitive, (uint32_t)g_plant.safety_violations);
            }
            if (st.in_invariant_terminal && (out.transition_kind == 1u || out.transition_kind == 2u)) {
                (void)TraceEvent(_NTO_TRACE_INSERTSUSEREVENT, TL_EV_OMEGA_TERMINAL,
                                 out.active_primitive, (uint32_t)g_plant.task_completed);
            }

            if (g_log_fp) {
                uint64_t elapsed_ms = (now >= g_plant.episode_t0_ns)
                                      ? (now - g_plant.episode_t0_ns) / 1000000ULL : 0ULL;
                uint64_t rem_commit_ms = (st.next_commit_ns > now)
                                         ? (st.next_commit_ns - now) / 1000000ULL : 0ULL;
                uint64_t local_auto_ms = st.local_autonomy_ns / 1000000ULL;
                const tl_primitive_contract *pc = tl_get_primitive(out.active_primitive);
                fprintf(g_log_fp,
                        "{\"act\":%u,\"tick\":%" PRIu64 ",\"t_ms\":%" PRIu64
                        ",\"gen\":%" PRIu64 ",\"node\":%u,\"prim\":%u,\"prim_name\":\"%s\""
                        ",\"assurance\":%u,\"trans\":%u,\"edge_pred\":%u"
                        ",\"z_mm\":%.3f,\"vz_mps\":%.4f,\"y_mm\":%.3f,\"fz_N\":%.3f"
                        ",\"arm_x_mm\":%.3f,\"commit_ms\":%" PRIu64 ",\"autonomy_ms\":%" PRIu64
                        ",\"unresolved\":%u,\"faults\":%u,\"tick_cycles\":%" PRIu64
                        ",\"violations\":%u,\"completed\":%u,\"slip\":%u,\"terminal\":%u}\n",
                        g_plant.act_id, g_plant.tick_count, elapsed_ms,
                        st.generation, out.active_node, out.active_primitive,
                        pc ? pc->name : "UNKNOWN",
                        out.assurance_mode, out.transition_kind, out.edge_predicate,
                        (double)g_plant.state.x[0] / 1000.0,
                        (double)g_plant.state.x[1] / 1000000.0,
                        (double)g_plant.state.x[2] / 1000.0,
                        (double)g_plant.state.x[3] / 1000.0,
                        (double)(g_plant.arm_x_offset_um + g_plant.state.x[2]) / 1000.0,
                        rem_commit_ms, local_auto_ms,
                        st.unresolved_predicates, st.fault_flags, tick_cycles,
                        g_plant.safety_violations, g_plant.task_completed,
                        g_plant.unmodeled_slip_active, st.in_invariant_terminal);
                fflush(g_log_fp);
            }
        }
        pthread_mutex_unlock(&g_lock);
    }
    return NULL;
}

static int io_devctl(resmgr_context_t *ctp, io_devctl_t *msg, RESMGR_OCB_T *ocb) {
    int status = iofunc_devctl_default(ctp, msg, ocb);
    if (status != _RESMGR_DEFAULT) return status;

    void *data = _DEVCTL_DATA(msg->i);
    size_t nbytes = 0;
    uint64_t now = mono_ns();

    switch (msg->i.dcmd) {
    case DCMD_TL_OMEGA_INSTALL: {
        if (msg->i.nbytes < (int)sizeof(tl_omega_install_msg)) return EINVAL;
        tl_omega_install_msg *m = (tl_omega_install_msg *)data;
        pthread_mutex_lock(&g_lock);
        /* P1 #8: Final entry recheck bounds are sourced EXCLUSIVELY from trusted live state
         * inside the executor (never trust caller-supplied override bounds on QNX!). */
        tl_executor_update_state(&g_exec, &g_plant.state, NULL);
        uint64_t c0 = ClockCycles();
        uint64_t new_gen = 0;
        uint32_t reasons = tl_install(&g_exec, &m->proposal, &m->cert, m->expected_gen,
                                      NULL, now, &new_gen);
        uint64_t cyc = ClockCycles() - c0;
        if (reasons == TL_V_OK && new_gen >= 2u) {
            g_plant.gen2_install_ns = now;
            g_plant.last_vision_ok_ns = 0u;
        }
        pthread_mutex_unlock(&g_lock);

        m->installed_gen = new_gen;
        m->verify_cycles = cyc;
        m->reasons = reasons;
        m->accepted = (reasons == TL_V_OK) ? 1u : 0u;
        (void)TraceEvent(_NTO_TRACE_INSERTSUSEREVENT,
                         m->accepted ? TL_EV_OMEGA_INSTALL_OK : TL_EV_OMEGA_INSTALL_REJ,
                         (uint32_t)new_gen, reasons);
        nbytes = sizeof(*m);
        break;
    }

    case DCMD_TL_OMEGA_OBSERVE: {
        if (msg->i.nbytes < (int)sizeof(tl_omega_observe_msg)) return EINVAL;
        tl_omega_observe_msg *m = (tl_omega_observe_msg *)data;
        pthread_mutex_lock(&g_lock);
        uint64_t c0 = ClockCycles();
        uint32_t tok_r = 0;
        uint32_t reasons = tl_observe(&g_exec, &m->evidence, now, &tok_r);
        uint64_t cyc = ClockCycles() - c0;
        if (reasons == TL_EV_OK && m->evidence.trusted_origin == TL_ORIGIN_VISION) {
            g_plant.last_vision_ok_ns = now;
        }
        pthread_mutex_unlock(&g_lock);

        m->eval_cycles = cyc;
        m->reasons = reasons;
        m->token_reasons = tok_r;
        (void)TraceEvent(_NTO_TRACE_INSERTSUSEREVENT,
                         (reasons == TL_EV_OK) ? TL_EV_OMEGA_OBSERVE_OK : TL_EV_OMEGA_OBSERVE_REJ,
                         m->evidence.predicate, reasons);
        nbytes = sizeof(*m);
        break;
    }

    case DCMD_TL_OMEGA_INSPECT: {
        if (msg->i.nbytes < (int)sizeof(tl_omega_inspect_msg)) return EINVAL;
        tl_omega_inspect_msg *m = (tl_omega_inspect_msg *)data;
        memset(m, 0, sizeof(*m));
        pthread_mutex_lock(&g_lock);
        tl_inspect(&g_exec, now, &m->status);
        m->state = g_plant.state;
        m->cycles_per_sec = g_cycles_per_sec;
        m->tick_count = g_plant.tick_count;
        m->elapsed_ms = (now >= g_plant.episode_t0_ns)
                        ? (now - g_plant.episode_t0_ns) / 1000000ULL : 0ULL;
        m->act_id = g_plant.act_id;
        m->accepted_installs = g_exec.accepted_installs;
        m->rejected_installs = g_exec.rejected_installs;
        m->rejected_evidence = g_exec.rejected_evidence;
        m->safety_violations = g_plant.safety_violations;
        m->task_completed = g_plant.task_completed;
        m->active_commitment_id = g_exec.active_commitment.commitment_id;
        m->peak_fz_mN = (int32_t)g_plant.peak_fz_mN;
        const tl_primitive_contract *pc = tl_get_primitive(m->status.active_primitive);
        if (pc) {
            m->current_occ_box = pc->occupancy;
            m->current_occ_box.x_lo_um += g_plant.arm_x_offset_um;
            m->current_occ_box.x_hi_um += g_plant.arm_x_offset_um;
        }
        if (g_exec.active_commitment.active) {
            m->committed_occ_box = g_exec.active_commitment.buckets[0];
            m->committed_occ_box.x_lo_um += g_plant.arm_x_offset_um;
            m->committed_occ_box.x_hi_um += g_plant.arm_x_offset_um;
        }
        pthread_mutex_unlock(&g_lock);
        nbytes = sizeof(*m);
        break;
    }

    case DCMD_TL_OMEGA_RESET: {
        if (msg->i.nbytes < (int)sizeof(tl_omega_reset_msg)) return EINVAL;
        const tl_omega_reset_msg *r = (const tl_omega_reset_msg *)data;
        pthread_mutex_lock(&g_lock);
        reset_plant_locked(r, now);
        pthread_mutex_unlock(&g_lock);
        break;
    }

    case DCMD_TL_OMEGA_INJECT_DIST: {
        if (msg->i.nbytes < (int)sizeof(tl_omega_dist_msg)) return EINVAL;
        const tl_omega_dist_msg *d = (const tl_omega_dist_msg *)data;
        pthread_mutex_lock(&g_lock);
        g_plant.pending_dist_kind = (int32_t)d->dist_kind;
        g_plant.pending_dy_um = d->delta_y_um;
        g_plant.pending_dfz_mN = d->delta_fz_mN;
        pthread_mutex_unlock(&g_lock);
        break;
    }

    case DCMD_TL_OMEGA_SENSOR_SNAP: {
        if (msg->i.nbytes < (int)sizeof(tl_omega_sensor_snap_msg)) return EINVAL;
        tl_omega_sensor_snap_msg *s = (tl_omega_sensor_snap_msg *)data;
        memset(s, 0, sizeof(*s));
        pthread_mutex_lock(&g_lock);
        s->capture_ns = now;
        s->active_generation = g_exec.generation;
        s->active_node = g_exec.active_node;
        s->active_primitive = g_exec.has_active
                              ? g_exec.active_plan.nodes[g_exec.active_node].primitive
                              : TL_PRIM_INVALID;
        /* Overhead vision ROI sees nominal slot geometry (blind to unmodeled_slip!) */
        s->vision_slot_occluded = (g_plant.true_mode == TL_MODE_OBSTRUCTED) ? 1u : 0u;
        s->vision_slot_y_um = (g_plant.true_mode == TL_MODE_DISPLACED) ? 12000 : 0;
        /* Tactile sensor receives ONLY physical kinematics + contact force measurements! */
        s->z_um = g_plant.state.x[0];
        s->y_um = g_plant.state.x[2];
        s->fz_mN = g_plant.state.x[3];
        s->fz_tactile_mN = g_plant.fz_tactile_mN;
        s->fy_tactile_mN = g_plant.fy_tactile_mN;
        uint64_t ref_ns = g_plant.last_vision_ok_ns ? g_plant.last_vision_ok_ns : g_plant.gen2_install_ns;
        s->vision_silence_ms = (g_exec.generation >= 2u && ref_ns > 0u && now >= ref_ns)
                               ? (uint32_t)((now - ref_ns) / UINT64_C(1000000))
                               : 0u;
        pthread_mutex_unlock(&g_lock);
        nbytes = sizeof(*s);
        break;
    }

    default:
        return ENOSYS;
    }

    memset(&msg->o, 0, sizeof(msg->o));
    msg->o.nbytes = (int32_t)nbytes;
    return _RESMGR_PTR(ctp, &msg->o, sizeof(msg->o) + nbytes);
}

int main(int argc, char **argv) {
    const char *dev_path = TL_OMEGA_DEFAULT_PATH;
    const char *log_path = NULL;
    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--path") == 0 && i + 1 < argc) {
            dev_path = argv[++i];
        } else if (strcmp(argv[i], "--out") == 0 && i + 1 < argc) {
            log_path = argv[++i];
        }
    }

    signal(SIGTERM, on_signal);
    signal(SIGINT, on_signal);

    if (log_path) {
        g_log_fp = fopen(log_path, "w");
        if (!g_log_fp) {
            perror("fopen --out");
            return 1;
        }
    }

    g_cycles_per_sec = SYSPAGE_ENTRY(qtime)->cycles_per_sec;

    /* Opt out of QNX timer coalescing for deterministic 10 ms ticks */
    uint64_t zero_tol = 0;
    (void)procmgr_timer_tolerance(0, &zero_tol, NULL);

    dispatch_t *dpp = dispatch_create();
    if (!dpp) {
        perror("dispatch_create");
        return 1;
    }

    resmgr_attr_t rattr;
    memset(&rattr, 0, sizeof(rattr));
    rattr.nparts_max = 2;
    rattr.msg_max_size = 32768;

    static resmgr_connect_funcs_t cfuncs;
    static resmgr_io_funcs_t ifuncs;
    static iofunc_attr_t attr;

    iofunc_func_init(_RESMGR_CONNECT_NFUNCS, &cfuncs, _RESMGR_IO_NFUNCS, &ifuncs);
    ifuncs.devctl = io_devctl;
    iofunc_attr_init(&attr, S_IFNAM | 0600, 0, 0);

    int id = resmgr_attach(dpp, &rattr, dev_path, _FTYPE_ANY, 0, &cfuncs, &ifuncs, &attr);
    if (id == -1) {
        perror("resmgr_attach");
        return 1;
    }

    /* Drop & lock unneeded privileges after path attach */
    int ab_rc = procmgr_ability(
        0,
        PROCMGR_ADN_ROOT | PROCMGR_AOP_DENY | PROCMGR_AID_SPAWN_SETUID,
        PROCMGR_ADN_ROOT | PROCMGR_AOP_DENY | PROCMGR_AID_REBOOT,
        PROCMGR_ADN_ROOT | PROCMGR_AOP_DENY | PROCMGR_AID_MOUNTIFS,
        PROCMGR_ADN_ROOT | PROCMGR_AOP_LOCK | PROCMGR_AID_SPAWN_SETUID,
        PROCMGR_AID_EOL
    );
    fprintf(stderr, "tl_omega_actuator_rm path=%s cycles_per_sec=%" PRIu64 " procmgr_ability_rc=%d\n",
            dev_path, g_cycles_per_sec, ab_rc);

    /* Initialize idle bootstrap state before starting RT executor thread */
    tl_omega_reset_msg init_r;
    memset(&init_r, 0, sizeof(init_r));
    reset_plant_locked(&init_r, mono_ns());
    g_plant.episode_active = 0u;

    pthread_t rt_tid;
    if (pthread_create(&rt_tid, NULL, rt_executor_thread, NULL) != 0) {
        perror("pthread_create rt_executor");
        return 1;
    }

    dispatch_context_t *ctp = dispatch_context_alloc(dpp);
    while (!g_stop) {
        ctp = dispatch_block(ctp);
        if (!ctp) {
            if (errno == EINTR) continue;
            break;
        }
        dispatch_handler(ctp);
    }

    g_stop = 1;
    pthread_join(rt_tid, NULL);
    if (g_log_fp) {
        fclose(g_log_fp);
    }
    fprintf(stderr, "tl_omega_actuator_rm exit clean ticks=%" PRIu64 " accepted=%u rejected=%u\n",
            g_plant.tick_count, g_exec.accepted_installs, g_exec.rejected_installs);
    return 0;
}
