#define _POSIX_C_SOURCE 200809L
#include "timelens.h"
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

/* Host microbenchmark only. Hot-cache, direct C calls; no IPC, logger, Python,
 * target scheduler or hardware device. Samples are BATCH AVERAGES, not
 * per-call latency distributions and never WCET evidence.
 */
enum { ITEMS = 256, BATCHES = 41, ITERATIONS = 200000 };
static tl_token a[ITEMS], b[ITEMS], merged[ITEMS];
static volatile uint64_t sink;

static uint64_t mono_ns(void) {
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC, &t) != 0) { perror("clock_gettime"); exit(1); }
    return (uint64_t)t.tv_sec * UINT64_C(1000000000) + (uint64_t)t.tv_nsec;
}

static uint64_t work(unsigned mode, const tl_policy *p) {
    uint64_t checksum = 0;
    for (unsigned i = 0; i < ITERATIONS; ++i) {
        unsigned j = i & (ITEMS - 1);
        tl_token out;
        if (mode == 0) {
            tl_join(&out, &a[j], &b[j]);
            checksum += out.source_mask + out.flags;
        } else if (mode == 1) {
            checksum += tl_evaluate(&merged[j], p, UINT64_C(100256000));
        } else {
            tl_join(&out, &a[j], &b[j]);
            checksum += tl_evaluate(&out, p, UINT64_C(100256000));
        }
    }
    sink = checksum;
    return checksum;
}

int main(void) {
    tl_policy p; tl_default_policy(&p);
    for (unsigned i = 0; i < ITEMS; ++i) {
        tl_leaf(&a[i], UINT64_C(100000000) + i * 1000u, 3, 1, 1, 1, 1);
        tl_leaf(&b[i], UINT64_C(100000000) + i * 1000u,
                (i % 7u) == 0 ? 19 : 3, 1, 1, 1, 2);
        tl_join(&merged[i], &a[i], &b[i]);
    }
    puts("{\n  \"kind\": \"host-hot-cache-batch-average-microbenchmark\",");
    printf("  \"iterations_per_batch\": %u, \"batches\": %u,\n", ITERATIONS, BATCHES);
    puts("  \"wcet_claim\": false, \"qnx_executed\": false,");
    puts("  \"workload\": \"256 resident token pairs; 37 calibration conflicts; direct C calls\",");
    puts("  \"ns_per_operation_batch_samples\": {");
    const char *names[] = {"join", "evaluate", "join_and_evaluate"};
    for (unsigned mode = 0; mode < 3; ++mode) {
        (void)work(mode, &p);
        printf("    \"%s\": [", names[mode]);
        for (unsigned k = 0; k < BATCHES; ++k) {
            const uint64_t start = mono_ns();
            (void)work(mode, &p);
            const uint64_t duration = mono_ns() - start;
            printf("%s%.6f", k ? ", " : "", (double)duration / ITERATIONS);
        }
        printf("]%s\n", mode < 2 ? "," : "");
    }
    printf("  },\n  \"checksum\": %" PRIu64 "\n}\n", sink);
    return 0;
}
