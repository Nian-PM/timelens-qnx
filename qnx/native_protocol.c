#include "native_protocol.h"
#include <math.h>
#include <string.h>

uint32_t tlq_validate_envelope(const tlq_request *q, uint64_t now_ns) {
    uint32_t reasons = 0;
    if (!q) return TLQ_R_ENVELOPE;
    if (q->header.type != TLQ_TYPE || q->header.version != TLQ_VERSION ||
        q->header.total_bytes != sizeof(*q) ||
        q->header.command_bytes != sizeof(q->command) ||
        q->header.reserved != 0 || q->header.request_id == 0 ||
        q->header.request_id > UINT32_MAX ||
        q->header.emitted_ns > now_ns ||
        q->header.execute_at_ns < q->header.emitted_ns ||
        q->header.expires_at_ns < q->header.execute_at_ns ||
        q->header.expires_at_ns - q->header.emitted_ns > TLQ_MAX_FUTURE_NS ||
        q->token.obs_max_ns > q->header.emitted_ns) {
        reasons |= TLQ_R_ENVELOPE;
    }
    if (now_ns > q->header.expires_at_ns) reasons |= TLQ_R_EXPIRED;
    if (!isfinite(q->command.target_world_x_m) ||
        !isfinite(q->command.target_world_y_m) ||
        fabs(q->command.target_world_x_m) > 2.0 ||
        fabs(q->command.target_world_y_m) > 2.0 ||
        q->command.close_gripper > 1 || q->command.reserved != 0) {
        reasons |= TLQ_R_COMMAND;
    }
    return reasons;
}

int tlq_make_case(tlq_request *q, const char *name, uint64_t now,
                  uint64_t request_id) {
    tl_token camera, left, right, pose, fused;
    uint64_t capture;
    uint64_t action;
    uint32_t pose_calib = 3;
    if (!q || !name || now < 1000 * TLQ_MS ||
        now > UINT64_MAX - TLQ_MAX_FUTURE_NS) return -1;
    if (strcmp(name, "healthy") && strcmp(name, "stale") &&
        strcmp(name, "skew") && strcmp(name, "calibration") &&
        strcmp(name, "unverified") && strcmp(name, "expired") &&
        strcmp(name, "cancel") && strcmp(name, "future") &&
        strcmp(name, "nan")) return -1;

    memset(q, 0, sizeof(*q));
    capture = now - ((!strcmp(name, "stale") ? 260 : 55) * TLQ_MS);
    action = now + 10 * TLQ_MS;
    q->header.type = TLQ_TYPE;
    q->header.version = TLQ_VERSION;
    q->header.total_bytes = (uint32_t)sizeof(*q);
    q->header.request_id = request_id;
    q->header.emitted_ns = now;
    q->header.execute_at_ns = action;
    q->header.expires_at_ns = action + 2 * TLQ_MS;
    q->header.command_bytes = (uint32_t)sizeof(q->command);
    q->command.target_world_x_m = 0.42;
    q->command.target_world_y_m = 0.02;
    q->command.close_gripper = 1;

    if (!strcmp(name, "expired")) {
        action = now - 10 * TLQ_MS;
        q->header.emitted_ns = now - 20 * TLQ_MS;
        q->header.execute_at_ns = action;
        q->header.expires_at_ns = action + 2 * TLQ_MS;
    }
    if (!strcmp(name, "calibration")) pose_calib = 19;
    tl_leaf(&camera, capture, 3, 1, 1, 1, 1);
    tl_leaf(&left, capture - TLQ_MS, pose_calib, 1, 1, 1, 2);
    tl_leaf(&right, capture + TLQ_MS, pose_calib, 1, 1, 1, 2);
    tl_interpolate(&pose, &left, &right, capture, now, 4 * TLQ_MS);
    if (!strcmp(name, "skew")) tl_leaf(&pose, now, 3, 1, 1, 1, 2);
    tl_fuse(&fused, &camera, &pose, 2 * TLQ_MS);
    /* A deliberately long *declared* prediction horizon lets the stale case
     * exercise the independent age policy. No numerical predictor is here.
     */
    tl_predict(&q->token, &fused, action, 300 * TLQ_MS);
    if (!strcmp(name, "unverified")) q->token.flags |= TL_F_UNVERIFIED;
    if (!strcmp(name, "future")) q->token.obs_max_ns = now + TLQ_MS;
    if (!strcmp(name, "nan")) q->command.target_world_x_m = NAN;
    return 0;
}
