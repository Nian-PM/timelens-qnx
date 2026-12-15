#ifndef TL_OMEGA_ABI_H
#define TL_OMEGA_ABI_H

/* TimeLens Omega — QNX 8.0 Native Multi-Process Resource Manager ABI.
 *
 * Three canonical TimeLens Omega operations exposed over QNX devctl()
 * without any kernel patches:
 *   1. DCMD_TL_OMEGA_INSTALL  -> tl_install()
 *   2. DCMD_TL_OMEGA_OBSERVE  -> tl_observe()
 *   3. DCMD_TL_OMEGA_INSPECT  -> tl_inspect()
 */

#include "tl_continuation.h"
#include <devctl.h>
#include <stdint.h>

#define TL_OMEGA_DEFAULT_PATH "/dev/timelens/omega"
#define TL_OMEGA_ARMA_PATH    "/dev/timelens/omega_armA"
#define TL_OMEGA_ARMB_PATH    "/dev/timelens/omega_armB"

/* Root key held ONLY by trusted executor (`tl_omega_actuator_rm.c`).
 * Each sensor producer compiles with ONLY its own derived per-origin subkey! */
#ifdef TL_OMEGA_TRUSTED_EXECUTOR
#define TL_OMEGA_KEY0 UINT64_C(0x544c4f4d45474130)
#define TL_OMEGA_KEY1 UINT64_C(0x514e5838304b4559)
#endif
#ifdef TL_OMEGA_VISION_PRODUCER
/* One-way SipHash-2-4 PRF derived for TL_ORIGIN_VISION (1u): siphash24("TLK0"/"TLK1"||1, KEY0, KEY1) */
#define TL_OMEGA_VIS_SUBKEY0 UINT64_C(0xaae140b6ded24046)
#define TL_OMEGA_VIS_SUBKEY1 UINT64_C(0x1d1fc6d522694e8c)
#endif
#ifdef TL_OMEGA_TACTILE_PRODUCER
/* One-way SipHash-2-4 PRF derived for TL_ORIGIN_TACTILE (2u): siphash24("TLK0"/"TLK1"||2, KEY0, KEY1) */
#define TL_OMEGA_TAC_SUBKEY0 UINT64_C(0x4d4e9adb22ca2783)
#define TL_OMEGA_TAC_SUBKEY1 UINT64_C(0x7352d63e5390acb3)
#endif

/* QNX instrumented kernel trace user event IDs (_NTO_TRACE_USERFIRST + 40..49) */
#define TL_EV_OMEGA_INSTALL_OK   (_NTO_TRACE_USERFIRST + 40)
#define TL_EV_OMEGA_INSTALL_REJ  (_NTO_TRACE_USERFIRST + 41)
#define TL_EV_OMEGA_OBSERVE_OK   (_NTO_TRACE_USERFIRST + 42)
#define TL_EV_OMEGA_OBSERVE_REJ  (_NTO_TRACE_USERFIRST + 43)
#define TL_EV_OMEGA_TICK         (_NTO_TRACE_USERFIRST + 44)
#define TL_EV_OMEGA_BRANCH       (_NTO_TRACE_USERFIRST + 45)
#define TL_EV_OMEGA_TIMEOUT_FB   (_NTO_TRACE_USERFIRST + 46)
#define TL_EV_OMEGA_RUPTURE      (_NTO_TRACE_USERFIRST + 47)
#define TL_EV_OMEGA_UNASSURED    (_NTO_TRACE_USERFIRST + 48)
#define TL_EV_OMEGA_TERMINAL     (_NTO_TRACE_USERFIRST + 49)

/* Hidden fixture contact modes (ground truth lives ONLY inside plant model) */
enum tl_fixture_mode {
    TL_MODE_ALIGNED    = 0u,
    TL_MODE_DISPLACED  = 1u,
    TL_MODE_OBSTRUCTED = 2u
};

/* Operation 1: tl_install() devctl payload */
typedef struct tl_omega_install_msg {
    /* Request */
    uint64_t        expected_gen;
    uint32_t        use_recheck_override;
    uint32_t        reserved;
    tl_state_bounds recheck_override;
    tl_continuation proposal;
    tl_certificate  cert;
    /* Reply */
    uint64_t        installed_gen;
    uint64_t        verify_cycles;
    uint32_t        reasons;
    uint32_t        accepted;
} tl_omega_install_msg;

/* Operation 2: tl_observe() devctl payload */
typedef struct tl_omega_observe_msg {
    /* Request */
    tl_evidence evidence;
    /* Reply */
    uint64_t    eval_cycles;
    uint32_t    reasons;
    uint32_t    token_reasons;
} tl_omega_observe_msg;

/* Operation 3: tl_inspect() devctl payload */
typedef struct tl_omega_inspect_msg {
    tl_status     status;
    tl_phys_state state;
    uint64_t      cycles_per_sec;
    uint64_t      tick_count;
    uint64_t      elapsed_ms;
    uint32_t      act_id;
    uint32_t      accepted_installs;
    uint32_t      rejected_installs;
    uint32_t      rejected_evidence;
    uint32_t      safety_violations;
    uint32_t      task_completed;
    uint32_t      active_commitment_id;
    int32_t       peak_fz_mN;
    tl_occ_box    current_occ_box;
    tl_occ_box    committed_occ_box;
} tl_omega_inspect_msg;

/* Lab harness reset & disturbance injection payloads (never part of trusted policy) */
typedef struct tl_omega_reset_msg {
    uint32_t                act_id;
    uint32_t                true_mode;       /* tl_fixture_mode */
    uint32_t                seed;
    int32_t                 arm_x_offset_um; /* 0 for single-arm/Arm A, +100000 for Arm B */
    tl_occupancy_commitment initial_commitment;
} tl_omega_reset_msg;

enum tl_dist_kind {
    TL_DIST_NONE            = 0u,
    TL_DIST_GUARDED_SHOCK   = 1u, /* Observable fixture shock inside G \ N -> DEGRADED recovery */
    TL_DIST_SEVERE_OUTSIDE_G= 2u, /* Shock outside G -> honest UNASSURED */
    TL_DIST_UNMODELED_SLIP  = 3u  /* Truly unobservable lateral slip negative control */
};

typedef struct tl_omega_dist_msg {
    uint32_t dist_kind;
    int32_t  delta_y_um;
    int32_t  delta_fz_mN;
    uint32_t reserved;
} tl_omega_dist_msg;

typedef struct tl_omega_sensor_snap_msg {
    uint64_t capture_ns;
    uint64_t active_generation;
    uint32_t active_node;
    uint32_t active_primitive;
    /* Vision camera measurement (overhead ROI; blind to unmodeled post-capture slip) */
    int32_t  vision_slot_y_um;
    uint32_t vision_slot_occluded;
    /* Physical compliant tactile probe measurements (NEVER exposes true_mode!) */
    int64_t  z_um;
    int64_t  y_um;
    int64_t  fz_mN;
    int64_t  fz_tactile_mN;
    int64_t  fy_tactile_mN;
    /* Live CLOCK_MONOTONIC silence duration since last accepted vision frame (or gen>=2 install) */
    uint32_t vision_silence_ms;
    uint32_t reserved;
} tl_omega_sensor_snap_msg;

#define DCMD_TL_OMEGA_INSTALL     __DIOTF(_DCMD_MISC, 40, tl_omega_install_msg)
#define DCMD_TL_OMEGA_OBSERVE     __DIOTF(_DCMD_MISC, 41, tl_omega_observe_msg)
#define DCMD_TL_OMEGA_INSPECT     __DIOF(_DCMD_MISC,  42, tl_omega_inspect_msg)
#define DCMD_TL_OMEGA_RESET       __DIOT(_DCMD_MISC,  43, tl_omega_reset_msg)
#define DCMD_TL_OMEGA_INJECT_DIST __DIOT(_DCMD_MISC,  44, tl_omega_dist_msg)
#define DCMD_TL_OMEGA_SENSOR_SNAP __DIOF(_DCMD_MISC,  45, tl_omega_sensor_snap_msg)

#endif /* TL_OMEGA_ABI_H */
