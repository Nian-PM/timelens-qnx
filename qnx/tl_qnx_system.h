#ifndef TIMELENS_QNX_SYSTEM_H
#define TIMELENS_QNX_SYSTEM_H

/* QNX 8.0 multi-process microkernel system ABI:
 *  - /dev/timelens/pose     : Historical Pose Resource Manager (devctl + tl_interpolate)
 *  - /dev/timelens/actuator : Actuator Gate & Closed-Loop Plant Resource Manager
 *  - _RESMGR_FLAG_BEFORE    : Tier-0 transparent interposer for unmodified POSIX binaries
 *  - timelens-relay-v1      : Native MsgSendv 3-IOV vision/cache relay channel
 *  - /timelens_evidence_ring: Wait-free SPSC POSIX shared-memory evidence ring
 */

#include "timelens.h"
#include <devctl.h>
#include <stdint.h>

#define TL_POSE_PATH       "/dev/timelens/pose"
#define TL_ACTUATOR_PATH   "/dev/timelens/actuator"
#define TL_RELAY_SERVICE   "timelens-relay-v1"
#define TL_SHM_RING_NAME   "/timelens_evidence_ring"

#define TL_MS_NS UINT64_C(1000000)
#define TL_US_NS UINT64_C(1000)

/* User trace events (_NTO_TRACE_USERFIRST + 30..39) */
#define TL_EV_POSE_INTERP     (_NTO_TRACE_USERFIRST + 30)
#define TL_EV_VISION_DONE     (_NTO_TRACE_USERFIRST + 31)
#define TL_EV_RELAY_TX        (_NTO_TRACE_USERFIRST + 32)
#define TL_EV_CTRL_SEND       (_NTO_TRACE_USERFIRST + 33)
#define TL_EV_GATE_EVAL       (_NTO_TRACE_USERFIRST + 34)
#define TL_EV_GATE_COMMIT     (_NTO_TRACE_USERFIRST + 35)
#define TL_EV_GATE_INHIBIT    (_NTO_TRACE_USERFIRST + 36)
#define TL_EV_TIER0_INTERCEPT (_NTO_TRACE_USERFIRST + 37)

/* Scenarios & methods */
enum tl_scenario_id {
    TL_SCEN_CLEAN = 0,
    TL_SCEN_CACHE_RETIMESTAMP = 1,
    TL_SCEN_CALIBRATION_MIX = 2,
    TL_SCEN_UNKNOWN_LINEAGE = 3,
    TL_SCEN_UNMODELED_SLIP = 4,
    TL_SCEN_COUNT = 5
};

enum tl_method_id {
    TL_METH_LATEST_POSE = 0,
    TL_METH_HEADER_ALIGNMENT = 1,
    TL_METH_GATE_ONLY = 2,
    TL_METH_TIMELENS = 3,
    TL_METH_COUNT = 4
};

/* Extra policy reason bits matching host/experiments.py & motion_replay.c */
#define TL_R_EXTRA_UNCERTAINTY UINT32_C(16384)
#define TL_R_WAIT_FRAMES       UINT32_C(32768)
#define TL_R_SEQ_ROLLBACK      UINT32_C(65536)
#define TL_R_EXPIRED_CMD       UINT32_C(1u << 25)
#define TL_R_BAD_CMD           UINT32_C(1u << 27)

/* Tier-0 envelope flags (interposer) */
#define TL_TIER0_OK            UINT32_C(0)
#define TL_TIER0_NAN           UINT32_C(1u << 0)
#define TL_TIER0_VEL_CLAMP     UINT32_C(1u << 1)
#define TL_TIER0_SLEW_CLAMP    UINT32_C(1u << 2)
#define TL_TIER0_STALE_HB      UINT32_C(1u << 3)
#define TL_TIER0_BAD_MAGIC     UINT32_C(1u << 4)

/* Pose Resource Manager devctl structures */
typedef struct tl_pose_sample_msg {
    uint64_t timestamp_ns;
    double   camera_x_m;
    uint32_t calib_id;
    uint32_t session_epoch;
} tl_pose_sample_msg;

typedef struct tl_pose_interp_msg {
    /* Request fields */
    uint64_t target_ns;
    uint64_t now_ns;
    uint64_t max_gap_ns;
    /* Reply fields */
    double   pose_x_m;
    uint64_t lo_ns;
    uint64_t hi_ns;
    uint32_t reasons;
    uint32_t found;
    tl_token token;
} tl_pose_interp_msg;

typedef struct tl_pose_latest_msg {
    uint64_t timestamp_ns;
    double   pose_x_m;
    uint32_t found;
    uint32_t reserved;
    tl_token token;
} tl_pose_latest_msg;

#define DCMD_TL_POSE_PUBLISH __DIOT(_DCMD_MISC, 1, tl_pose_sample_msg)
#define DCMD_TL_POSE_INTERP  __DIOTF(_DCMD_MISC, 2, tl_pose_interp_msg)
#define DCMD_TL_POSE_LATEST  __DIOF(_DCMD_MISC, 3, tl_pose_latest_msg)
#define DCMD_TL_POSE_RESET   __DION(_DCMD_MISC, 4)

/* Actuator & Plant Resource Manager devctl structures */
typedef struct tl_act_reset_msg {
    uint32_t scenario_id;
    uint32_t method_id;
    uint32_t seed;
    uint32_t reserved;
    uint64_t episode_t0_ns;
} tl_act_reset_msg;

typedef struct tl_act_sensor_msg {
    /* Request */
    uint64_t query_ns;
    /* Reply: sensor measurements at elapsed episode time */
    uint64_t capture_ns;
    double   elapsed_s;
    double   camera_x_m;
    double   relative_x_m;
    double   belt_hat_mps;
    double   object_truth_x_m; /* For scoring/telemetry ONLY, never controller */
    uint32_t active_calib_id;
    uint32_t frame_calib_id;
    uint32_t slip_active;
    uint32_t reserved;
} tl_act_sensor_msg;

typedef struct tl_act_cmd_msg {
    /* Request */
    uint64_t seq;
    uint64_t emitted_ns;
    uint64_t expires_at_ns;
    uint64_t capture_ns;
    uint64_t header_ns;
    uint64_t pose_query_ns;
    int64_t  frame_seq;
    double   target_x_m;
    double   belt_hat_mps;
    double   bound_m;
    uint32_t method_id;
    uint32_t scenario_id;
    uint32_t close_requested;
    uint32_t header_valid; /* For conventional baselines */
    tl_token token;
    /* Reply */
    uint64_t decision_ns;
    uint64_t eval_cycles;
    uint64_t step_dt_ns;
    uint32_t reasons;
    uint32_t accepted;
    uint32_t vm_stall;
    uint32_t state_code; /* 0=IDLE, 1=TRACK, 2=BRAKE, 3=HOLD */
    double   gripper_x_m;
    double   gripper_v_mps;
    double   object_truth_x_m;
    double   error_mm;
    double   commanded_accel_mps2;
} tl_act_cmd_msg;

#define DCMD_TL_ACT_RESET      __DIOT(_DCMD_MISC, 10, tl_act_reset_msg)
#define DCMD_TL_ACT_GET_SENSOR __DIOTF(_DCMD_MISC, 11, tl_act_sensor_msg)
#define DCMD_TL_ACT_TIER1_CMD  __DIOTF(_DCMD_MISC, 12, tl_act_cmd_msg)

/* Native MsgSendv 3-IOV Vision -> Cache Relay -> Controller messages */
#define TL_RELAY_MSG_PUSH UINT16_C(0x5450)
#define TL_RELAY_MSG_PULL UINT16_C(0x5451)
#define TL_RELAY_MSG_CFG  UINT16_C(0x5452)

typedef struct tl_relay_hdr {
    uint16_t type;
    uint16_t version;
    uint32_t scenario_id;
    uint64_t seq;
    uint64_t emitted_ns;
    uint64_t header_ns;
    uint64_t vision_release_ns;
    uint64_t vision_done_ns;
} tl_relay_hdr;

typedef struct tl_relay_payload {
    int64_t  frame_seq;
    double   relative_x_m;
    double   belt_hat_mps;
    uint32_t active_calib_id;
    uint32_t frame_calib_id;
    uint32_t lineage_unknown;
    uint32_t retimestamped_injected; /* Diagnostic only, NEVER read by checker */
} tl_relay_payload;

typedef struct tl_relay_frame {
    tl_relay_hdr     hdr;
    tl_token         token;
    tl_relay_payload payload;
} tl_relay_frame;

/* Legacy POSIX write() command (NO timelens.h types — for Tier-0 demo) */
#define TL_LEGACY_MAGIC UINT32_C(0x4C454730) /* "LEG0" */
typedef struct tl_legacy_cmd {
    uint32_t magic;
    uint32_t close_gripper;
    uint64_t seq;
    double   velocity_mps;
} tl_legacy_cmd;

/* Lock-free SPSC Shared-Memory Evidence Ring */
#define TL_RING_CAPACITY 2048u

typedef struct tl_evidence_rec {
    uint64_t seq;
    uint64_t decision_ns;
    uint64_t capture_ns;
    uint64_t header_ns;
    uint64_t pose_query_ns;
    uint64_t eval_cycles;
    uint64_t step_dt_ns;
    int64_t  frame_seq;
    uint32_t scenario_id;
    uint32_t method_id;
    uint32_t reasons;
    uint32_t accepted;
    uint32_t state_code;
    uint32_t close_requested;
    uint32_t vm_stall;
    uint32_t calib_id;
    uint32_t active_calib_id;
    uint32_t token_flags;
    double   elapsed_s;
    double   gripper_x_m;
    double   object_truth_x_m;
    double   target_x_m;
    double   error_mm;
    double   bound_m;
} tl_evidence_rec;

typedef struct tl_shm_ring {
    uint32_t magic;
    uint32_t capacity;
    _Atomic uint64_t head;           /* Written by producer (actuator_rm) */
    _Atomic uint64_t tail;           /* Written by consumer (exporter) */
    _Atomic uint64_t dropped_events; /* Never silently drop */
    _Atomic uint64_t total_written;
    uint64_t cycles_per_sec;
    tl_evidence_rec slots[TL_RING_CAPACITY];
} tl_shm_ring;

#endif
