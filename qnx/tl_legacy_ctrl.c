/* Standalone unmodified legacy POSIX actuator controller.
 *
 * Notice: ZERO #include "timelens.h", ZERO QNX-specific IPC calls.
 * Uses only standard POSIX open() / write() / clock_nanosleep() to send raw
 * velocity commands to /dev/timelens/actuator.
 *
 * Demonstrates QNX _RESMGR_FLAG_BEFORE Tier-0 interposition:
 * the exact same compiled binary (identical SHA-256) runs unprotected or
 * transparently guarded by tl_interposer without changing a single line.
 */
#include <fcntl.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

#define LEGACY_ACTUATOR_PATH "/dev/timelens/actuator"
#define LEGACY_MAGIC         UINT32_C(0x4C454730)

typedef struct legacy_cmd {
    uint32_t magic;
    uint32_t close_gripper;
    uint64_t seq;
    double   velocity_mps;
} legacy_cmd;

static void sleep_ms(long ms) {
    struct timespec ts = { ms / 1000, (ms % 1000) * 1000000L };
    nanosleep(&ts, NULL);
}

int main(void) {
    int fd = open(LEGACY_ACTUATOR_PATH, O_WRONLY);
    if (fd == -1) {
        perror("legacy open(" LEGACY_ACTUATOR_PATH ")");
        return EXIT_FAILURE;
    }

    /* 7 test commands: nominal ramp, runaway overspeed, NaN, slew spike,
     * heartbeat stall (>60ms), and recovery nominal command. */
    struct {
        const char *label;
        double vel;
        uint32_t close_flag;
        long delay_before_ms;
    } script[] = {
        { "nominal_1",       0.04, 0,  10 },
        { "nominal_2",       0.08, 0,  10 },
        { "nominal_3",       0.12, 1,  10 },
        { "overspeed_fault", 9.50, 1,  10 },
        { "nan_fault",       NAN,  1,  10 },
        { "slew_spike",      1.40, 1,  10 },
        { "stale_heartbeat", 0.25, 1, 100 },
        { "nominal_recover", 0.05, 0,  10 }
    };

    for (size_t i = 0; i < sizeof(script) / sizeof(script[0]); ++i) {
        sleep_ms(script[i].delay_before_ms);
        legacy_cmd cmd = {
            .magic = LEGACY_MAGIC,
            .close_gripper = script[i].close_flag,
            .seq = (uint64_t)(i + 1),
            .velocity_mps = script[i].vel
        };
        ssize_t w = write(fd, &cmd, sizeof(cmd));
        fprintf(stderr, "legacy_ctrl sent seq=%zu (%s) write_rc=%zd\n",
                i + 1, script[i].label, w);
    }

    close(fd);
    return EXIT_SUCCESS;
}
