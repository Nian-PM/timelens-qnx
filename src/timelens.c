#include "timelens.h"

#include <math.h>
#include <string.h>

static uint64_t umin(uint64_t a, uint64_t b) { return a < b ? a : b; }
static uint64_t umax(uint64_t a, uint64_t b) { return a > b ? a : b; }

static tl_token malformed(void) {
    tl_token out = {0};
    out.magic = TL_MAGIC;
    out.schema = TL_SCHEMA;
    out.flags = TL_F_MALFORMED;
    return out;
}

/* Structural validation is separated from inherited semantic failure flags:
 * a conflicting but canonical summary is still a member of the join domain.
 */
static int structurally_valid(const tl_token *t) {
    if (!t || t->magic != TL_MAGIC || t->schema != TL_SCHEMA ||
        (t->flags & (uint16_t)~TL_KNOWN_FLAGS) != 0 ||
        t->obs_min_ns > t->obs_max_ns ||
        t->state_min_ns > t->state_max_ns) return 0;
    if ((t->flags & TL_F_CALIB_CONFLICT) && t->calib_id != 0) return 0;
    if ((t->flags & TL_F_SESSION_CONFLICT) && t->session_epoch != 0) return 0;
    if ((t->flags & TL_F_CLOCK_CONFLICT) && t->clock_domain != 0) return 0;
    if ((t->flags & TL_F_CONFIG_CONFLICT) && t->config_domain != 0) return 0;
    if (t->source_mask == 0 &&
        !(t->flags & (TL_F_UNVERIFIED | TL_F_MALFORMED))) return 0;
    return 1;
}

size_t tl_token_size(void) { return sizeof(tl_token); }
size_t tl_policy_size(void) { return sizeof(tl_policy); }

void tl_default_policy(tl_policy *out) {
    if (!out) return;
    *out = (tl_policy){
        .max_obs_age_ns = UINT64_C(85000000),
        .max_state_skew_ns = UINT64_C(2000000),
        .max_target_error_ns = UINT64_C(2000000),
        .required_source_mask = UINT64_C(3),
        .expected_calib_id = 3,
        .expected_session_epoch = 1,
        .expected_clock_domain = 1,
        .expected_config_domain = 1
    };
}

void tl_leaf(tl_token *out, uint64_t capture_ns, uint32_t calib_id,
             uint32_t session_epoch, uint32_t clock_domain,
             uint32_t config_domain, uint64_t source_mask) {
    if (!out) return;
    *out = (tl_token){
        .magic = TL_MAGIC, .schema = TL_SCHEMA,
        .flags = source_mask ? 0 : TL_F_UNVERIFIED,
        .obs_min_ns = capture_ns, .obs_max_ns = capture_ns,
        .state_min_ns = capture_ns, .state_max_ns = capture_ns,
        .calib_id = calib_id, .session_epoch = session_epoch,
        .clock_domain = clock_domain, .config_domain = config_domain,
        .source_mask = source_mask
    };
}

uint32_t tl_validate(const tl_token *in) {
    if (!structurally_valid(in)) return TL_R_MALFORMED;
    if (in->flags & TL_F_MALFORMED) return TL_R_MALFORMED;
    uint32_t result = (uint32_t)(in->flags & TL_FAILURE_FLAGS);
    if (in->source_mask == 0) result |= TL_R_UNVERIFIED;
    return result;
}

static uint32_t flat_join(uint32_t a, uint32_t b, uint16_t inherited,
                          uint16_t conflict_flag, uint16_t *flags) {
    if ((inherited & conflict_flag) != 0 || a != b) {
        *flags = (uint16_t)(*flags | conflict_flag);
        return 0;  /* Canonical top: no operand-dependent retained ID. */
    }
    return a;
}

void tl_join(tl_token *out, const tl_token *a, const tl_token *b) {
    if (!out) return;
    if (!structurally_valid(a) || !structurally_valid(b) ||
        (a->flags & TL_F_MALFORMED) || (b->flags & TL_F_MALFORMED)) {
        *out = malformed();
        return;
    }
    tl_token result = {0};
    result.magic = TL_MAGIC;
    result.schema = TL_SCHEMA;
    result.flags = (uint16_t)(a->flags | b->flags);
    result.obs_min_ns = umin(a->obs_min_ns, b->obs_min_ns);
    result.obs_max_ns = umax(a->obs_max_ns, b->obs_max_ns);
    result.state_min_ns = umin(a->state_min_ns, b->state_min_ns);
    result.state_max_ns = umax(a->state_max_ns, b->state_max_ns);
    const uint16_t inherited = result.flags;
    result.calib_id = flat_join(a->calib_id, b->calib_id, inherited,
                                TL_F_CALIB_CONFLICT, &result.flags);
    result.session_epoch = flat_join(a->session_epoch, b->session_epoch,
                                     inherited, TL_F_SESSION_CONFLICT,
                                     &result.flags);
    result.clock_domain = flat_join(a->clock_domain, b->clock_domain,
                                    inherited, TL_F_CLOCK_CONFLICT,
                                    &result.flags);
    result.config_domain = flat_join(a->config_domain, b->config_domain,
                                     inherited, TL_F_CONFIG_CONFLICT,
                                     &result.flags);
    result.source_mask = a->source_mask | b->source_mask;
    *out = result;
}

uint32_t tl_fuse(tl_token *out, const tl_token *a, const tl_token *b,
                 uint64_t max_skew_ns) {
    if (!out) return TL_R_MALFORMED;
    tl_token result;
    tl_join(&result, a, b);
    if (!(result.flags & TL_F_MALFORMED) &&
        result.state_max_ns - result.state_min_ns > max_skew_ns)
        result.flags = (uint16_t)(result.flags | TL_F_ALIGNMENT);
    *out = result;
    return tl_validate(out);
}

uint32_t tl_interpolate(tl_token *out, const tl_token *left,
                        const tl_token *right, uint64_t target_ns,
                        uint64_t available_ns, uint64_t max_gap_ns) {
    if (!out) return TL_R_MALFORMED;
    tl_token result;
    tl_join(&result, left, right);
    uint32_t errors = tl_validate(&result);
    if (errors) {
        /* A transformation cannot remove a previous failed contract. */
        *out = result;
        return errors;
    }
    if (left->state_min_ns != left->state_max_ns ||
        right->state_min_ns != right->state_max_ns ||
        left->source_mask != right->source_mask ||
        left->state_min_ns >= right->state_min_ns ||
        target_ns < left->state_min_ns || target_ns > right->state_min_ns ||
        right->state_min_ns - left->state_min_ns > max_gap_ns ||
        result.obs_max_ns > available_ns || target_ns > available_ns) {
        result.flags = (uint16_t)(result.flags | TL_F_INTERP_INVALID);
    } else {
        result.state_min_ns = target_ns;
        result.state_max_ns = target_ns;
        result.flags = (uint16_t)(result.flags | TL_F_INTERPOLATED);
    }
    *out = result;
    return tl_validate(out);
}

uint32_t tl_predict(tl_token *out, const tl_token *in, uint64_t target_ns,
                    uint64_t max_horizon_ns) {
    if (!out) return TL_R_MALFORMED;
    if (!structurally_valid(in)) {
        *out = malformed();
        return TL_R_MALFORMED;
    }
    tl_token result = *in;
    uint32_t errors = tl_validate(in);
    if (errors) { *out = result; return errors; }
    if (in->state_min_ns != in->state_max_ns) {
        result.flags = (uint16_t)(result.flags | TL_F_ALIGNMENT);
    }
    /* Cap total horizon from immutable support, not from a preceding
     * prediction's target: repeated short predictions cannot launder age.
     * This oldest-support bound is conservative and specific to this demo.
     */
    if (target_ns < in->state_max_ns || target_ns < in->obs_min_ns ||
        (target_ns >= in->obs_min_ns &&
         target_ns - in->obs_min_ns > max_horizon_ns)) {
        result.flags = (uint16_t)(result.flags | TL_F_PREDICT_INVALID);
    }
    if ((result.flags & TL_FAILURE_FLAGS) == 0) {
        result.state_min_ns = target_ns;
        result.state_max_ns = target_ns;
        result.flags = (uint16_t)(result.flags | TL_F_PREDICTED);
    }
    *out = result;
    return tl_validate(out);
}

static uint64_t unsigned_distance(uint64_t a, uint64_t b) {
    return a > b ? a - b : b - a;
}

uint32_t tl_evaluate(const tl_token *in, const tl_policy *policy,
                     uint64_t action_ns) {
    if (!policy) return TL_R_POLICY;
    uint32_t result = tl_validate(in);
    if (result & TL_R_MALFORMED) return result;
    /* Empty requirements can accidentally disable the entire sensing guard. */
    if (policy->required_source_mask == 0) result |= TL_R_POLICY;
    if (in->calib_id != policy->expected_calib_id) result |= TL_R_CALIB;
    if (in->session_epoch != policy->expected_session_epoch) result |= TL_R_SESSION;
    if (in->clock_domain != policy->expected_clock_domain) result |= TL_R_CLOCK;
    if (in->config_domain != policy->expected_config_domain) result |= TL_R_CONFIG;
    if ((in->source_mask & policy->required_source_mask) != policy->required_source_mask)
        result |= TL_R_MISSING_SOURCE;
    if (in->obs_max_ns > action_ns) result |= TL_R_FUTURE_OBSERVATION;
    if (action_ns >= in->obs_min_ns &&
        action_ns - in->obs_min_ns > policy->max_obs_age_ns) result |= TL_R_STALE;
    if (in->state_max_ns - in->state_min_ns > policy->max_state_skew_ns)
        result |= TL_R_ALIGNMENT;
    if (unsigned_distance(in->state_min_ns, action_ns) > policy->max_target_error_ns ||
        unsigned_distance(in->state_max_ns, action_ns) > policy->max_target_error_ns)
        result |= TL_R_TARGET_TIME;
    return result;
}

double tl_lerp(double left_value, double right_value,
                uint64_t left_ns, uint64_t right_ns, uint64_t target_ns) {
    if (!isfinite(left_value) || !isfinite(right_value) || left_ns >= right_ns ||
        target_ns < left_ns || target_ns > right_ns) return NAN;
    double fraction = (double)(target_ns - left_ns) / (double)(right_ns - left_ns);
    /* This expression avoids overflowing right_value - left_value when the
     * finite endpoints have opposite signs near the double range limit. */
    double result = (1.0 - fraction) * left_value + fraction * right_value;
    return isfinite(result) ? result : NAN;
}

double tl_stop_velocity(double previous_mps, double max_decel_mps2,
                         double dt_seconds) {
    if (!isfinite(previous_mps) || !isfinite(max_decel_mps2) ||
        !isfinite(dt_seconds) || max_decel_mps2 <= 0.0 || dt_seconds <= 0.0)
        return NAN;
    const double step = max_decel_mps2 * dt_seconds;
    if (!isfinite(step)) return NAN;
    const double magnitude = fabs(previous_mps);
    if (magnitude <= step) return 0.0;
    return copysign(magnitude - step, previous_mps);
}
