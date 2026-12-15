#ifndef TIMELENS_H
#define TIMELENS_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Prototype contract: one monotonic clock domain and one system-wide
 * configuration/session domain per deployment. IDs are full non-recycled
 * identifiers within a run. This is a bounded summary, not a signature or a
 * proof of arbitrary program internals. Message emit/span IDs belong in the
 * transport envelope; graph completeness belongs in the evidence manifest.
 */
#define TL_MAGIC UINT32_C(0x544c4e53)
#define TL_SCHEMA UINT16_C(1)

enum tl_flags {
    TL_F_MALFORMED       = 1u << 0,
    TL_F_UNVERIFIED      = 1u << 1,
    TL_F_CALIB_CONFLICT  = 1u << 2,
    TL_F_SESSION_CONFLICT= 1u << 3,
    TL_F_CLOCK_CONFLICT  = 1u << 4,
    TL_F_CONFIG_CONFLICT = 1u << 5,
    TL_F_ALIGNMENT      = 1u << 6,
    TL_F_INTERP_INVALID = 1u << 7,
    TL_F_PREDICT_INVALID= 1u << 8,
    TL_F_INTERPOLATED   = 1u << 9,
    TL_F_PREDICTED      = 1u << 10,
    TL_F_RELAYED        = 1u << 11
};
#define TL_FAILURE_FLAGS UINT16_C(0x01ff)
#define TL_KNOWN_FLAGS UINT16_C(0x0fff)

enum tl_reason {
    TL_R_MALFORMED        = 1u << 0,
    TL_R_UNVERIFIED       = 1u << 1,
    TL_R_CALIB            = 1u << 2,
    TL_R_SESSION          = 1u << 3,
    TL_R_CLOCK            = 1u << 4,
    TL_R_CONFIG           = 1u << 5,
    TL_R_ALIGNMENT        = 1u << 6,
    TL_R_INTERPOLATION    = 1u << 7,
    TL_R_PREDICTION       = 1u << 8,
    TL_R_STALE            = 1u << 9,
    TL_R_FUTURE_OBSERVATION=1u << 10,
    TL_R_TARGET_TIME      = 1u << 11,
    TL_R_MISSING_SOURCE   = 1u << 12,
    TL_R_POLICY          = 1u << 13
};

/* Natural 8-byte alignment, 64 bytes on the supported ABI. Being 64 bytes does
 * not imply cache-line alignment or any platform-independent timing bound.
 * Observation support is deliberately kept distinct from state target time.
 * Calibration/session/clock/config conflicts are canonical tops (id == 0).
 * source_mask records presence of up to 64 declared sources, not frame IDs.
 */
typedef struct tl_token {
    uint32_t magic;
    uint16_t schema;
    uint16_t flags;
    uint64_t obs_min_ns;
    uint64_t obs_max_ns;
    uint64_t state_min_ns;
    uint64_t state_max_ns;
    uint32_t calib_id;
    uint32_t session_epoch;
    uint32_t clock_domain;
    uint32_t config_domain;
    uint64_t source_mask;
} tl_token;

/* Age is a conservative finite-window demo policy for dynamic inputs. It must
 * not be imposed on arbitrary filter history or static calibration evidence.
 * expected_* refer to the currently authorized snapshot, preventing two old
 * but mutually consistent inputs from passing after a coordinated update.
 */
typedef struct tl_policy {
    uint64_t max_obs_age_ns;
    uint64_t max_state_skew_ns;
    uint64_t max_target_error_ns;
    uint64_t required_source_mask;
    uint32_t expected_calib_id;
    uint32_t expected_session_epoch;
    uint32_t expected_clock_domain;
    uint32_t expected_config_domain;
} tl_policy;

#if defined(__cplusplus)
static_assert(sizeof(tl_token) == 64, "Unexpected TimeLens token ABI");
static_assert(sizeof(tl_policy) == 48, "Unexpected TimeLens policy ABI");
#else
_Static_assert(sizeof(tl_token) == 64, "Unexpected TimeLens token ABI");
_Static_assert(sizeof(tl_policy) == 48, "Unexpected TimeLens policy ABI");
#endif

size_t tl_token_size(void);
size_t tl_policy_size(void);
void tl_default_policy(tl_policy *out);
void tl_leaf(tl_token *out, uint64_t capture_ns, uint32_t calib_id,
             uint32_t session_epoch, uint32_t clock_domain,
             uint32_t config_domain, uint64_t source_mask);
uint32_t tl_validate(const tl_token *in);

/* Pure summary join: associative, commutative and idempotent for canonical
 * well-formed summaries. It records support union, not a physical fusion.
 * Functions support out == an input. Null input produces a malformed token.
 */
void tl_join(tl_token *out, const tl_token *a, const tl_token *b);

/* Checked metadata operations. The caller must perform the corresponding
 * value computation with the same parents and assumptions. These functions
 * cannot verify arbitrary numeric transforms or dishonest provenance.
 * Existing failure bits are sticky. No generic "set target time" API exists.
 */
uint32_t tl_fuse(tl_token *out, const tl_token *a, const tl_token *b,
                 uint64_t max_skew_ns);
uint32_t tl_interpolate(tl_token *out, const tl_token *left,
                        const tl_token *right, uint64_t target_ns,
                        uint64_t available_ns, uint64_t max_gap_ns);
/* Requires a point-valued state time. Horizon is target - obs_min_ns, so a
 * chain of short predictions cannot reset its total support age. This is a
 * conservative finite-window demo bound, not a universal filter policy. */
uint32_t tl_predict(tl_token *out, const tl_token *in, uint64_t target_ns,
                    uint64_t max_horizon_ns);
uint32_t tl_evaluate(const tl_token *in, const tl_policy *policy,
                     uint64_t action_ns);

/* Linear interpolation of a scalar value; metadata checks are still required.
 * Returns NaN for malformed input. No floating point is used by the token API.
 */
double tl_lerp(double left_value, double right_value,
                uint64_t left_ns, uint64_t right_ns, uint64_t target_ns);

/* Command slew limiter for a 1-D velocity-controlled demo. It bounds commanded
 * acceleration only, not the real plant response, jerk, or collision risk.
 * Invalid/nonfinite parameters return NaN and must trigger adapter fault.
 */
double tl_stop_velocity(double previous_mps, double max_decel_mps2,
                         double dt_seconds);

#ifdef __cplusplus
}
#endif
#endif
