#include "timelens.h"

#include <float.h>
#include <inttypes.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define NS_MS(x) (UINT64_C(x) * UINT64_C(1000000))
static unsigned long assertions;
static unsigned test_groups;
#define CHECK(x) do { ++assertions; if (!(x)) { \
    fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); \
} } while (0)
#define GROUP(name) do { ++test_groups; puts("[PASS] " name); } while (0)

static tl_token leaf(uint64_t ns, uint32_t calib, uint64_t sources) {
    tl_token out;
    tl_leaf(&out, ns, calib, 1, 1, 1, sources);
    return out;
}

static int equal(const tl_token *a, const tl_token *b) {
    return memcmp(a, b, sizeof(*a)) == 0;
}

static uint64_t rng_state = UINT64_C(0x2c091ecf1dec2026);
static uint64_t random64(void) {
    uint64_t x = rng_state;
    x ^= x >> 12; x ^= x << 25; x ^= x >> 27;
    rng_state = x;
    return x * UINT64_C(2685821657736338717);
}

static tl_token random_token(void) {
    tl_token a, b, out;
    uint64_t t = random64();
    tl_leaf(&a, t, (uint32_t)(random64() & 7), (uint32_t)(random64() & 3),
            (uint32_t)(random64() & 1), (uint32_t)(random64() & 1),
            UINT64_C(1) << (random64() & 63));
    if (random64() & 1) a.flags |= TL_F_RELAYED;
    if (random64() & 1) a.flags |= TL_F_UNVERIFIED;
    if ((random64() & 7) == 0) a.flags |= TL_F_ALIGNMENT;
    b = a;
    if ((random64() & 3) == 0) {
        tl_leaf(&b, random64(), (uint32_t)(random64() & 7),
                (uint32_t)(random64() & 3), (uint32_t)(random64() & 1),
                (uint32_t)(random64() & 1), UINT64_C(1) << (random64() & 63));
    }
    tl_join(&out, &a, &b);
    return out;
}

static void test_abi_and_lattice(void) {
    CHECK(tl_token_size() == 64);
    CHECK(tl_policy_size() == 48);
    CHECK(offsetof(tl_token, obs_min_ns) == 8);
    CHECK(offsetof(tl_token, source_mask) == 56);
    tl_token a = leaf(NS_MS(100), 3, 1), b = leaf(NS_MS(100), 19, 2);
    tl_token ab, ba;
    tl_join(&ab, &a, &b); tl_join(&ba, &b, &a);
    CHECK(equal(&ab, &ba));
    CHECK((ab.flags & TL_F_CALIB_CONFLICT) != 0);
    CHECK(ab.calib_id == 0);
    CHECK((UINT32_C(1) << (3 & 15)) == (UINT32_C(1) << (19 & 15)));
    GROUP("64-byte ABI; 3/19 conflict with canonical top");

    for (unsigned i = 0; i < 200000; ++i) {
        a = random_token(); b = random_token(); tl_token c = random_token();
        tl_token aa, bc, lhs, rhs;
        tl_join(&ab, &a, &b); tl_join(&ba, &b, &a); CHECK(equal(&ab, &ba));
        tl_join(&aa, &a, &a); CHECK(equal(&aa, &a));
        tl_join(&lhs, &ab, &c); tl_join(&bc, &b, &c);
        tl_join(&rhs, &a, &bc); CHECK(equal(&lhs, &rhs));
        tl_token alias = a; tl_join(&alias, &alias, &b); CHECK(equal(&alias, &ab));
    }
    GROUP("200,000 seeded triples: commutative, associative, idempotent, alias-safe");
}

static void test_alignment_and_prediction(void) {
    tl_token camera = leaf(NS_MS(100), 3, 1), pose = leaf(NS_MS(155), 3, 2);
    tl_token fused, predicted;
    CHECK(tl_fuse(&fused, &camera, &pose, NS_MS(2)) & TL_R_ALIGNMENT);
    CHECK(tl_predict(&predicted, &fused, NS_MS(156), NS_MS(85)) & TL_R_ALIGNMENT);
    CHECK(predicted.state_min_ns == NS_MS(100));
    CHECK(predicted.state_max_ns == NS_MS(155));
    tl_token joined;
    tl_join(&joined, &camera, &pose);
    CHECK(tl_predict(&predicted, &joined, NS_MS(156), NS_MS(85)) & TL_R_ALIGNMENT);
    GROUP("wrong-time fusion remains rejected through later prediction");

    tl_token left = leaf(NS_MS(90), 3, 2), right = leaf(NS_MS(110), 3, 2), interp;
    CHECK(tl_interpolate(&interp, &left, &right, NS_MS(100), NS_MS(155), NS_MS(20)) == 0);
    CHECK(interp.obs_min_ns == NS_MS(90) && interp.obs_max_ns == NS_MS(110));
    CHECK(interp.state_min_ns == NS_MS(100) && interp.state_max_ns == NS_MS(100));
    CHECK(tl_fuse(&fused, &camera, &interp, NS_MS(2)) == 0);
    CHECK(tl_predict(&predicted, &fused, NS_MS(156), NS_MS(85)) == 0);
    tl_policy policy; tl_default_policy(&policy);
    CHECK(tl_evaluate(&predicted, &policy, NS_MS(156)) == 0);
    CHECK(tl_interpolate(&interp, &left, &right, NS_MS(100), NS_MS(155), NS_MS(10)) & TL_R_INTERPOLATION);
    GROUP("20ms support is legal with 20ms gap policy; 10ms policy rejects it");

    CHECK(tl_interpolate(&interp, &left, &right, NS_MS(100), NS_MS(105), NS_MS(20)) & TL_R_INTERPOLATION);
    CHECK(tl_interpolate(&interp, &left, &right, NS_MS(111), NS_MS(155), NS_MS(20)) & TL_R_INTERPOLATION);
    CHECK(tl_interpolate(&interp, &right, &left, NS_MS(100), NS_MS(155), NS_MS(20)) & TL_R_INTERPOLATION);
    CHECK(tl_interpolate(&interp, &left, &left, NS_MS(90), NS_MS(155), NS_MS(20)) & TL_R_INTERPOLATION);
    right.source_mask = 4;
    CHECK(tl_interpolate(&interp, &left, &right, NS_MS(100), NS_MS(155), NS_MS(20)) & TL_R_INTERPOLATION);
    GROUP("interpolation rejects unavailable future support, nonbrackets, and wrong source");

    tl_token raw = leaf(NS_MS(100), 3, 3), first, second;
    CHECK(tl_predict(&first, &raw, NS_MS(150), NS_MS(85)) == 0);
    CHECK(tl_predict(&second, &first, NS_MS(200), NS_MS(85)) & TL_R_PREDICTION);
    CHECK(second.obs_min_ns == NS_MS(100));
    CHECK(tl_predict(&second, &first, NS_MS(140), NS_MS(85)) & TL_R_PREDICTION);
    GROUP("repeated prediction cannot reset total horizon; backward prediction rejected");
}

static void test_gate_contracts(void) {
    tl_policy policy; tl_default_policy(&policy);
    tl_token valid = leaf(NS_MS(100), 3, 3), t;
    CHECK(tl_predict(&valid, &valid, NS_MS(155), NS_MS(85)) == 0);
    CHECK(tl_evaluate(&valid, &policy, NS_MS(155)) == 0);
    tl_policy short_age = policy; short_age.max_obs_age_ns = NS_MS(25);
    CHECK(tl_evaluate(&valid, &short_age, NS_MS(155)) & TL_R_STALE);
    CHECK(tl_evaluate(&valid, &policy, NS_MS(160)) & TL_R_TARGET_TIME);
    CHECK(tl_evaluate(&valid, &policy, NS_MS(190)) & TL_R_STALE);
    t = valid; t.flags |= TL_F_RELAYED;
    CHECK(tl_evaluate(&t, &policy, NS_MS(155)) == 0);
    /* Emit-time rewrite cannot affect immutable observed support. */
    t = leaf(NS_MS(100), 3, 3);
    CHECK(tl_predict(&t, &t, NS_MS(360), NS_MS(500)) == 0);
    t.flags |= TL_F_RELAYED;
    CHECK(tl_evaluate(&t, &policy, NS_MS(360)) & TL_R_STALE);
    GROUP("55ms normal latency passes 85ms policy; stale relay ignores fresh envelope");

    t = valid; t.source_mask = 1;
    CHECK(tl_evaluate(&t, &policy, NS_MS(155)) & TL_R_MISSING_SOURCE);
    t = valid; t.flags |= TL_F_UNVERIFIED;
    CHECK(tl_evaluate(&t, &policy, NS_MS(155)) & TL_R_UNVERIFIED);
    t = valid; t.calib_id = 19;
    CHECK(tl_evaluate(&t, &policy, NS_MS(155)) & TL_R_CALIB);
    t = valid; t.session_epoch = 2;
    CHECK(tl_evaluate(&t, &policy, NS_MS(155)) & TL_R_SESSION);
    t = valid; t.clock_domain = 2;
    CHECK(tl_evaluate(&t, &policy, NS_MS(155)) & TL_R_CLOCK);
    t = valid; t.config_domain = 2;
    CHECK(tl_evaluate(&t, &policy, NS_MS(155)) & TL_R_CONFIG);
    t = leaf(NS_MS(156), 3, 3);
    CHECK(tl_evaluate(&t, &policy, NS_MS(155)) & TL_R_FUTURE_OBSERVATION);
    policy.required_source_mask = 0;
    CHECK(tl_evaluate(&valid, &policy, NS_MS(155)) & TL_R_POLICY);
    GROUP("gate checks required sources and active calibration/session/clock/config");
}

static void test_malformed_and_boundaries(void) {
    tl_token a = leaf(NS_MS(100), 3, 3), t, merged;
    tl_policy policy; tl_default_policy(&policy);
    t = a; t.schema = 99;
    CHECK(tl_evaluate(&t, &policy, NS_MS(100)) & TL_R_MALFORMED);
    t = a; t.magic = 0;
    CHECK(tl_validate(&t) & TL_R_MALFORMED);
    t = a; t.flags |= UINT16_C(0x8000);
    CHECK(tl_validate(&t) & TL_R_MALFORMED);
    t = a; t.obs_min_ns = NS_MS(101);
    CHECK(tl_validate(&t) & TL_R_MALFORMED);
    t = a; t.state_max_ns = NS_MS(99);
    CHECK(tl_validate(&t) & TL_R_MALFORMED);
    t = a; t.flags |= TL_F_CALIB_CONFLICT; /* Noncanonical top. */
    CHECK(tl_validate(&t) & TL_R_MALFORMED);
    CHECK(tl_validate(NULL) & TL_R_MALFORMED);
    CHECK(tl_evaluate(&a, NULL, NS_MS(100)) & TL_R_POLICY);
    tl_join(&merged, &a, NULL);
    CHECK(tl_validate(&merged) & TL_R_MALFORMED);
    tl_join(&t, &a, &merged); CHECK(equal(&t, &merged));
    tl_join(&t, &merged, &a); CHECK(equal(&t, &merged));
    tl_join(&t, &merged, &merged); CHECK(equal(&t, &merged));
    tl_leaf(&t, NS_MS(100), 3, 1, 1, 1, 0);
    CHECK(tl_validate(&t) & TL_R_UNVERIFIED);
    tl_join(&merged, &a, &t);
    CHECK(tl_validate(&merged) & TL_R_UNVERIFIED);
    GROUP("malformed version/ranges/flags/nulls fail closed; unknown ancestry sticky");

    a = leaf(UINT64_MAX - 10, UINT32_MAX, UINT64_MAX);
    CHECK(tl_predict(&t, &a, UINT64_MAX, 10) == 0);
    CHECK(tl_predict(&t, &a, UINT64_MAX, 9) & TL_R_PREDICTION);
    CHECK(tl_predict(&t, &a, 0, UINT64_MAX) & TL_R_PREDICTION);
    policy.expected_calib_id = UINT32_MAX;
    CHECK(tl_predict(&t, &a, UINT64_MAX, 10) == 0);
    CHECK(tl_evaluate(&t, &policy, UINT64_MAX) == 0);
    CHECK(tl_evaluate(&t, &policy, 0) & TL_R_FUTURE_OBSERVATION);
    tl_token zero = leaf(0, UINT32_MAX, UINT64_MAX);
    CHECK(tl_evaluate(&zero, &policy, UINT64_MAX) & TL_R_STALE);
    GROUP("uint64 boundaries handled without subtraction wraparound");
}

static void test_numeric_helpers(void) {
    CHECK(fabs(tl_lerp(1, 3, 90, 110, 100) - 2) < 1e-12);
    CHECK(isnan(tl_lerp(1, 3, 90, 90, 90)));
    CHECK(isnan(tl_lerp(1, 3, 90, 110, 120)));
    CHECK(isnan(tl_lerp(NAN, 3, 90, 110, 100)));
    CHECK(tl_lerp(-DBL_MAX, DBL_MAX, 90, 110, 100) == 0.0);
    CHECK(fabs(tl_stop_velocity(1, 4, .002) - .992) < 1e-14);
    CHECK(isnan(tl_stop_velocity(1, 4, 0)));
    CHECK(isnan(tl_stop_velocity(1, -4, .002)));
    CHECK(isnan(tl_stop_velocity(INFINITY, 4, .002)));
    CHECK(isnan(tl_stop_velocity(1, DBL_MAX, DBL_MAX)));
    double velocity = 1, distance = 0;
    unsigned steps = 0;
    while (velocity != 0 && steps < 1000) {
        double next = tl_stop_velocity(velocity, 4, .002);
        CHECK(next >= 0 && next <= velocity);
        CHECK(fabs(next - velocity) <= .008 + 1e-14);
        distance += (velocity + next) * 0.5 * .002;
        velocity = next; ++steps;
    }
    CHECK(steps == 125);
    CHECK(fabs(distance - .125) < 1e-12);
    CHECK(fabs((.8 - 1) / .001) > 199.9);
    for (unsigned i = 0; i < 100000; ++i) {
        double v = ((double)(random64() % 2000000) / 100000.0) - 10.0;
        double dt = .0001 + (double)(random64() % 100) / 100000;
        double decel = .01 + (double)(random64() % 1000) / 100;
        double next = tl_stop_velocity(v, decel, dt);
        CHECK(isfinite(next));
        CHECK(fabs(next) <= fabs(v));
        CHECK(fabs(next - v) <= decel * dt + 1e-14);
        CHECK(v == 0 || next == 0 || signbit(next) == signbit(v));
    }
    printf("CONTROL stopping_steps=%u stopping_time_s=%.3f stopping_distance_m=%.6f\n",
            steps, steps * .002, distance);
    GROUP("100,000 slew cases plus 1m/s stop: 250ms, 125mm in ideal model");
}

int main(void) {
    test_abi_and_lattice();
    test_alignment_and_prediction();
    test_gate_contracts();
    test_malformed_and_boundaries();
    test_numeric_helpers();
    printf("RESULT groups=%u assertions=%lu status=PASS seed=0x2c091ecf1dec2026\n",
            test_groups, assertions);
    return 0;
}
