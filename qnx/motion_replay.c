/* Independent C closed-loop logical-time experiment over exogenous inputs.
 * This is not a scheduler benchmark or a replay of recorded actuator commands.
 * Each method owns and integrates its own x/v state. Truth enters score() only.
 * Portable C11: compile on a host or with qcc for a QNX target.
 */
#include "timelens.h"
#include <ctype.h>
#include <errno.h>
#include <fenv.h>
#include <inttypes.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DT 0.002
#define DURATION 3.0
#define PICK_TIME 1.5
#define RECOVERY_TIME 2.75
#define WINDOW_M 0.008
#define MAX_ACCEL 4.0
#define MAX_VELOCITY 1.5
#define KP 18.0
#define WARMUP_S 0.2
#define DISTINCT_FRAMES 3
#define ORIGIN_NS UINT64_C(10000000000)
#define MS UINT64_C(1000000)
#define AGE_BUDGET_NS (130 * MS)
#define PREDICTION_BUDGET_NS (125 * MS)
#define SKEW_BUDGET_NS (2 * MS)
#define POSE_GAP_NS (4 * MS)
#define TARGET_ERROR_NS (2 * MS)
#define REQUIRED_SOURCES UINT64_C(7)
#define BOUND_BASE_M 0.0008
#define BOUND_SPEED_MPS 0.008
#define BOUND_ACCEL_MPS2 0.35
#define BOUND_TIMING_S 0.001
#define BOUND_TIMING_SPEED_MPS 0.35
#define SERVO_RESERVE_M 0.002
#define MODEL_CONTRACT "timelens-motion-v1"
#define EXTRA_UNCERTAINTY UINT32_C(16384)
#define WAIT_FRAMES UINT32_C(32768)
#define SEQ_ROLLBACK UINT32_C(65536)
#define EXPECTED_ROWS 1501
#define REASON_COUNT 17

enum method { LATEST_POSE, HEADER_ALIGNMENT, GATE_ONLY, TIMELENS, METHODS };
static const char *method_names[METHODS] = {
    "latest_pose", "header_alignment", "gate_only", "timelens"
};
static const char *reason_names[REASON_COUNT] = {
    "MALFORMED", "UNVERIFIED", "CALIBRATION", "SESSION", "CLOCK", "CONFIG",
    "ALIGNMENT", "INTERPOLATION", "PREDICTION_HORIZON", "OBSERVATION_AGE",
    "FUTURE_OBSERVATION", "TARGET_TIME", "MISSING_SOURCE", "POLICY",
    "UNCERTAINTY_BUDGET", "WAIT_DISTINCT_FRAMES", "SOURCE_SEQUENCE_ROLLBACK"
};

/* No ground truth, reference actuator state, or recorded control input appears
 * in this observation type. controller_decision() accepts only this type. */
typedef struct observation {
    double time_s;
    double capture_s;
    double header_s;
    int64_t sequence;
    uint32_t frame_calib;
    uint32_t active_calib;
    double relative_x;
    double belt_hat;
    double pose_now_x;
    double pose_capture_x;
    double pose_header_x;
    double pose_lo_s;
    double pose_hi_s;
    int lineage_unknown;
} observation;

typedef struct score_row {
    observation input;
    double truth_x;
} score_row;

typedef struct controller_state {
    double x;
    double velocity;
    int64_t last_good_sequence;
    unsigned good_streak;
    uint64_t ready;
    uint64_t accepted;
    uint64_t rejected;
    uint64_t false_reject;
    uint64_t pass_count;
    uint64_t reason_counts[REASON_COUNT];
    double max_acceleration;
    int close;
    int hit;
    int recovered;
    int have_pick;
    int have_recovery;
    double pick_error_mm;
    double recovery_error_mm;
} controller_state;

typedef struct decision {
    int has_target;
    int accepted;
    uint32_t reasons;
    double target_x;
    double old_velocity;
    double age_s;
    double bound_m;
    const char *state;
} decision;

static uint64_t logical_ns(double t) {
    /* CSV time is validated inside a small nonnegative range. FE_TONEAREST
     * below matches Python round() for nanosecond ties. */
    return ORIGIN_NS + (uint64_t)llrint(t * 1000000000.0);
}

static double clamp(double x, double lo, double hi) {
    return fmin(hi, fmax(lo, x));
}

static void leaf(tl_token *t, double at, uint64_t mask, uint32_t calibration) {
    tl_leaf(t, logical_ns(at), calibration, 1, 1, 1, mask);
}

static decision controller_decision(controller_state *s, const observation *o,
                                    enum method method, int clean_scenario) {
    decision d;
    double desired = 0.0;
    memset(&d, 0, sizeof(d));
    d.reasons = TL_R_UNVERIFIED;
    d.old_velocity = s->velocity;
    if (o->sequence >= 0) {
        tl_token camera, pose, belt, fused_a, fused, predicted;
        tl_policy policy;
        d.has_target = 1;
        d.age_s = o->time_s - o->capture_s;
        leaf(&camera, o->capture_s, 1, o->frame_calib);
        if (o->lineage_unknown) camera.flags |= TL_F_UNVERIFIED;
        leaf(&belt, o->capture_s, 4, o->frame_calib);
        if (method == LATEST_POSE || method == GATE_ONLY) {
            d.target_x = o->relative_x + o->pose_now_x;
            leaf(&pose, o->time_s, 2, o->active_calib);
        } else {
            tl_token left, right;
            double query = method == TIMELENS ? o->capture_s : o->header_s;
            double pose_value = method == TIMELENS ? o->pose_capture_x : o->pose_header_x;
            d.target_x = o->relative_x + pose_value + o->belt_hat * (o->time_s - query);
            /* The conventional header method does not enforce this metadata:
             * its comparison policy below trusts the public header instead.
             * For TimeLens, both numeric pose and lineage query capture time. */
            leaf(&left, o->pose_lo_s, 2, o->active_calib);
            leaf(&right, o->pose_hi_s, 2, o->active_calib);
            tl_interpolate(&pose, &left, &right, logical_ns(o->capture_s),
                           logical_ns(o->time_s), POSE_GAP_NS);
        }
        tl_fuse(&fused_a, &camera, &pose, SKEW_BUDGET_NS);
        tl_fuse(&fused, &fused_a, &belt, SKEW_BUDGET_NS);
        tl_predict(&predicted, &fused, logical_ns(o->time_s), PREDICTION_BUDGET_NS);
        tl_default_policy(&policy);
        policy.max_obs_age_ns = AGE_BUDGET_NS;
        policy.max_state_skew_ns = SKEW_BUDGET_NS;
        policy.max_target_error_ns = TARGET_ERROR_NS;
        policy.required_source_mask = REQUIRED_SOURCES;
        policy.expected_calib_id = o->active_calib;
        d.reasons = tl_evaluate(&predicted, &policy, logical_ns(o->time_s));
        d.bound_m = BOUND_BASE_M + BOUND_SPEED_MPS * d.age_s +
                    0.5 * BOUND_ACCEL_MPS2 * d.age_s * d.age_s +
                    BOUND_TIMING_SPEED_MPS * BOUND_TIMING_S;
        if (d.bound_m + SERVO_RESERVE_M > WINDOW_M) d.reasons |= EXTRA_UNCERTAINTY;

        if (method == LATEST_POSE || method == HEADER_ALIGNMENT) {
            double header_age = o->time_s - o->header_s;
            d.reasons = header_age >= 0.0 && header_age <= (double)AGE_BUDGET_NS / 1e9 ? 0 : TL_R_STALE;
            d.accepted = d.reasons == 0;
        } else {
            if (d.reasons != 0) {
                s->good_streak = 0;
            } else if (s->last_good_sequence < 0 || o->sequence > s->last_good_sequence) {
                ++s->good_streak;
                s->last_good_sequence = o->sequence;
            } else if (o->sequence < s->last_good_sequence) {
                s->good_streak = 0;
                d.reasons |= SEQ_ROLLBACK;
            }
            d.accepted = d.reasons == 0 && s->good_streak >= DISTINCT_FRAMES;
            if (!d.accepted && d.reasons == 0) d.reasons = WAIT_FRAMES;
        }
        if (o->time_s >= WARMUP_S) {
            ++s->ready;
            if (d.accepted) ++s->accepted;
            else {
                ++s->rejected;
                if (clean_scenario) ++s->false_reject;
            }
            if (d.reasons == 0) ++s->pass_count;
            else for (unsigned bit = 0; bit < REASON_COUNT; ++bit)
                if (d.reasons & (UINT32_C(1) << bit)) ++s->reason_counts[bit];
        }
    }
    if (d.accepted) {
        double error_to_estimate = d.target_x - s->x;
        double relative_limit = 0.85 * sqrt(2.0 * MAX_ACCEL * fabs(error_to_estimate));
        double relative_velocity = clamp(KP * error_to_estimate,
                                          -relative_limit, relative_limit);
        desired = clamp(o->belt_hat + relative_velocity, -MAX_VELOCITY, MAX_VELOCITY);
        d.state = "TRACK";
    } else {
        d.state = fabs(s->velocity) > 0.000001 ? "BRAKE" :
                     o->time_s < WARMUP_S ? "WARMUP" : "HOLD";
    }
    s->velocity += clamp(desired - s->velocity, -MAX_ACCEL * DT, MAX_ACCEL * DT);
    s->max_acceleration = fmax(s->max_acceleration,
                               fabs(s->velocity - d.old_velocity) / DT);
    return d;
}

static double score(controller_state *s, const decision *d,
                    double time_s, double truth_x) {
    /* The only consumer of ground truth, other than trace serialization. */
    double error = fabs(s->x - truth_x);
    if (fabs(time_s - PICK_TIME) < DT / 3.0) {
        s->have_pick = 1;
        s->close = d->accepted;
        s->hit = d->accepted && error <= WINDOW_M;
        s->pick_error_mm = error * 1000.0;
    }
    if (fabs(time_s - RECOVERY_TIME) < DT / 3.0) {
        s->have_recovery = 1;
        s->recovered = d->accepted && error <= WINDOW_M;
        s->recovery_error_mm = error * 1000.0;
    }
    return error;
}

static int integral_in(double value, double lo, double hi) {
    return value >= lo && value <= hi && trunc(value) == value;
}

static int parse_row(char *line, score_row *row) {
    double columns[15];
    char *cursor = line;
    for (int col = 0; col < 15; ++col) {
        char *end;
        errno = 0;
        columns[col] = strtod(cursor, &end);
        if (end == cursor || errno == ERANGE || !isfinite(columns[col])) return -1;
        cursor = end;
        while (*cursor == ' ' || *cursor == '\t') ++cursor;
        if (col < 14) {
            if (*cursor++ != ',') return -1;
        } else {
            while (isspace((unsigned char)*cursor)) ++cursor;
            if (*cursor) return -1;
        }
    }
    if (!integral_in(columns[4], -1, 1000000000) ||
        !integral_in(columns[5], 0, UINT32_MAX) ||
        !integral_in(columns[6], 1, UINT32_MAX) ||
        !integral_in(columns[14], 0, 1)) return -1;
    const int time_columns[] = {0, 2, 3, 12, 13};
    for (size_t i = 0; i < sizeof(time_columns)/sizeof(time_columns[0]); ++i)
        if (columns[time_columns[i]] < 0 || columns[time_columns[i]] > DURATION + 1) return -1;
    for (int col = 0; col < 15; ++col)
        if (col != 4 && col != 5 && col != 6 && fabs(columns[col]) > 1000000) return -1;
    row->input = (observation){
        .time_s = columns[0], .capture_s = columns[2], .header_s = columns[3],
        .sequence = (int64_t)columns[4], .frame_calib = (uint32_t)columns[5],
        .active_calib = (uint32_t)columns[6], .relative_x = columns[7],
        .belt_hat = columns[8], .pose_now_x = columns[9],
        .pose_capture_x = columns[10], .pose_header_x = columns[11],
        .pose_lo_s = columns[12], .pose_hi_s = columns[13],
        .lineage_unknown = (int)columns[14]
    };
    row->truth_x = columns[1];
    return 0;
}

static void write_trace(FILE *out, enum method method, const score_row *row,
                        const controller_state *s, const decision *d, double error) {
    fprintf(out, "%s,%.17g,%.17g,%.17g,", method_names[method], row->input.time_s,
            row->truth_x, s->x);
    if (d->has_target) fprintf(out, "%.17g", d->target_x);
    fprintf(out, ",%.17g,%s,%d,%" PRIu32 ",%.17g,%.17g,%" PRId64 ",%u\n",
            s->velocity, d->state, d->accepted, d->reasons, error * 1000.0,
            d->age_s * 1000.0, row->input.sequence, s->good_streak);
}

static const char *json_bool(int value) { return value ? "true" : "false"; }

static void print_summary(const controller_state *s, enum method method,
                          const char *scenario, unsigned long long seed, size_t rows) {
#if defined(__QNXNTO__)
    const char *build_target = "qnx";
#else
    const char *build_target = "host";
#endif
    printf("{\"scenario\":\"%s\",\"seed\":%llu,\"method\":\"%s\","
           "\"model_contract\":\"" MODEL_CONTRACT "\","
           "\"build_target\":\"%s\",\"logical_time\":true,\"scheduler_measured\":false,"
           "\"input_rows\":%zu,\"close\":%s,\"hit\":%s,\"miss\":%s,\"blocked\":%s,"
           "\"pick_error_mm\":%.17g,\"recovered\":%s,\"recovery_error_mm\":%.17g,"
           "\"ready\":%" PRIu64 ",\"accepted\":%" PRIu64 ",\"rejected\":%" PRIu64
           ",\"false_reject\":%" PRIu64 ",\"max_command_accel_mps2\":%.17g,\"reasons\":{",
           scenario, seed, method_names[method], build_target, rows,
           json_bool(s->close), json_bool(s->hit), json_bool(s->close && !s->hit),
           json_bool(!s->close), s->pick_error_mm, json_bool(s->recovered),
           s->recovery_error_mm, s->ready, s->accepted, s->rejected, s->false_reject,
           s->max_acceleration);
    int needs_comma = 0;
    if (s->pass_count) {
        printf("\"PASS\":%" PRIu64, s->pass_count);
        needs_comma = 1;
    }
    for (unsigned bit = 0; bit < REASON_COUNT; ++bit) if (s->reason_counts[bit]) {
        printf("%s\"%s\":%" PRIu64, needs_comma ? "," : "", reason_names[bit],
               s->reason_counts[bit]);
        needs_comma = 1;
    }
    printf("}}\n");
}

static int valid_label(const char *s) {
    if (!*s || strlen(s) > 80) return 0;
    for (; *s; ++s) if (!isalnum((unsigned char)*s) && *s != '_' && *s != '-') return 0;
    return 1;
}

static void print_model(void) {
    printf("{\"model_contract\":\"" MODEL_CONTRACT "\",\"dt_s\":%.17g,"
           "\"duration_s\":%.17g,\"input_rows\":%d,\"grasp_window_mm\":%.17g,"
           "\"pick_time_s\":%.17g,\"recovery_check_time_s\":%.17g,"
           "\"max_velocity_mps\":%.17g,\"max_acceleration_mps2\":%.17g,"
           "\"controller_kp\":%.17g,\"observation_age_budget_ms\":%" PRIu64
           ",\"prediction_horizon_budget_ms\":%" PRIu64
           ",\"max_state_skew_ms\":%" PRIu64 ",\"pose_gap_budget_ms\":%" PRIu64
           ",\"target_time_error_ms\":%" PRIu64 ",\"required_source_mask\":%" PRIu64
           ",\"recovery_distinct_frames\":%d,\"warmup_s\":%.17g,"
           "\"modeled_action_delay_s\":0,\"bounded_error\":{"
           "\"base_m\":%.17g,\"velocity_error_mps\":%.17g,"
           "\"acceleration_mps2\":%.17g,\"actuation_time_error_s\":%.17g,"
           "\"servo_reserve_m\":%.17g},\"timing_error_speed_mps\":%.17g}\n",
           DT, DURATION, EXPECTED_ROWS, WINDOW_M * 1000.0, PICK_TIME, RECOVERY_TIME,
           MAX_VELOCITY, MAX_ACCEL, KP, AGE_BUDGET_NS / MS,
           PREDICTION_BUDGET_NS / MS, SKEW_BUDGET_NS / MS, POSE_GAP_NS / MS,
           TARGET_ERROR_NS / MS, REQUIRED_SOURCES, DISTINCT_FRAMES, WARMUP_S,
           BOUND_BASE_M, BOUND_SPEED_MPS, BOUND_ACCEL_MPS2, BOUND_TIMING_S,
           SERVO_RESERVE_M, BOUND_TIMING_SPEED_MPS);
}

int main(int argc, char **argv) {
    const char *scenario = "provided_tape", *trace_path = NULL;
    unsigned long long seed = 0;
    FILE *input, *trace = NULL;
    char line[4096];
    size_t rows = 0;
    controller_state methods[METHODS];
    const char *header = "time_s,truth_x,camera_capture_s,header_s,frame_seq,frame_calib,"
        "active_calib,relative_x,belt_hat,pose_now_x,pose_capture_x,pose_header_x,"
        "pose_lo_s,pose_hi_s,lineage_unknown";
    if (argc == 2 && !strcmp(argv[1], "--describe-model")) {
        print_model(); return EXIT_SUCCESS;
    }
    if (argc < 2 || !strcmp(argv[1], "--help")) {
        fprintf(stderr, "usage: %s input.csv [--scenario NAME] [--seed N] [--trace output.csv]\n"
                        "Logical time only; independently integrates four controllers; no scheduler claim.\n",
                argv[0]);
        return argc < 2 ? EXIT_FAILURE : EXIT_SUCCESS;
    }
    for (int i = 2; i < argc; i += 2) {
        if (i + 1 >= argc) { fputs("missing option value\n", stderr); return EXIT_FAILURE; }
        if (!strcmp(argv[i], "--scenario")) {
            scenario = argv[i + 1];
            if (!valid_label(scenario)) { fputs("invalid scenario label\n", stderr); return EXIT_FAILURE; }
        } else if (!strcmp(argv[i], "--seed")) {
            char *end;
            errno = 0;
            seed = strtoull(argv[i + 1], &end, 10);
            if (errno || *end || end == argv[i + 1] || argv[i + 1][0] == '-') {
                fputs("invalid seed label\n", stderr); return EXIT_FAILURE;
            }
        } else if (!strcmp(argv[i], "--trace")) trace_path = argv[i + 1];
        else { fputs("unknown option\n", stderr); return EXIT_FAILURE; }
    }
    if (fesetround(FE_TONEAREST)) { fputs("cannot set round-to-nearest\n", stderr); return EXIT_FAILURE; }
    input = fopen(argv[1], "r");
    if (!input) { perror("input tape"); return EXIT_FAILURE; }
    if (!fgets(line, sizeof(line), input)) { fputs("empty tape\n", stderr); fclose(input); return EXIT_FAILURE; }
    line[strcspn(line, "\r\n")] = '\0';
    if (strcmp(line, header)) { fputs("unexpected CSV schema\n", stderr); fclose(input); return EXIT_FAILURE; }
    if (trace_path) {
        /* C11 exclusive creation also prevents accidentally overwriting the
         * input tape through this optional output argument. */
        trace = fopen(trace_path, "wx");
        if (!trace) { perror("trace output"); fclose(input); return EXIT_FAILURE; }
        fputs("method,time_s,truth_x,gripper_x,target_x,velocity_mps,state,accepted,reason_bits,"
              "error_mm,age_ms,frame_seq,distinct_good_frames\n", trace);
    }
    memset(methods, 0, sizeof(methods));
    for (int method = 0; method < METHODS; ++method) {
        methods[method].x = 0.08;
        methods[method].last_good_sequence = -1;
    }
    while (fgets(line, sizeof(line), input)) {
        score_row row;
        if (rows >= EXPECTED_ROWS || parse_row(line, &row) ||
            fabs(row.input.time_s - (double)rows * DT) > 1e-9) {
            fprintf(stderr, "invalid numeric row or 2 ms time grid at input line %zu\n", rows + 2);
            fclose(input); if (trace) fclose(trace); return EXIT_FAILURE;
        }
        for (int method = 0; method < METHODS; ++method) {
            controller_state *state = &methods[method];
            decision d = controller_decision(state, &row.input, (enum method)method,
                                              !strcmp(scenario, "clean"));
            double error = score(state, &d, row.input.time_s, row.truth_x);
            if (trace) write_trace(trace, (enum method)method, &row, state, &d, error);
            /* Advance each method's OWN plant after decision-time scoring. */
            state->x += 0.5 * (d.old_velocity + state->velocity) * DT;
        }
        ++rows;
    }
    if (ferror(input) || rows != EXPECTED_ROWS) {
        fprintf(stderr, "expected %d input rows, read %zu\n", EXPECTED_ROWS, rows);
        fclose(input); if (trace) fclose(trace); return EXIT_FAILURE;
    }
    fclose(input);
    if (trace && fclose(trace)) { perror("trace close"); return EXIT_FAILURE; }
    for (int method = 0; method < METHODS; ++method) {
        if (!methods[method].have_pick || !methods[method].have_recovery) return EXIT_FAILURE;
        print_summary(&methods[method], (enum method)method, scenario, seed, rows);
    }
    return EXIT_SUCCESS;
}
