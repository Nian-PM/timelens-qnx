/* Portable checks of the *same* protocol validation and case generator used
 * by native.c. Passing these does not validate QNX headers, IPC, or tracing.
 */
#include "native_protocol.h"
#include <assert.h>
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

int main(void) {
    const uint64_t now = UINT64_C(5000000000);
    tl_policy policy;
    tlq_request q;
    uint32_t r;
    unsigned checks = 0;
    tl_default_policy(&policy);
    assert(tlq_make_case(&q, "healthy", now, 1) == 0);
    assert(tlq_validate_envelope(&q, now) == 0); ++checks;
    assert(tl_evaluate(&q.token, &policy, q.header.execute_at_ns) == 0); ++checks;
    /* Synthetic healthy metadata has old physical support despite fresh emit. */
    assert(q.header.emitted_ns - q.token.obs_min_ns == 56 * TLQ_MS); ++checks;
    assert(q.token.state_min_ns == now + 10 * TLQ_MS); ++checks;

    const struct { const char *name; uint32_t reason; } cases[] = {
        { "stale", TL_R_STALE }, { "skew", TL_R_ALIGNMENT },
        { "calibration", TL_R_CALIB }, { "unverified", TL_R_UNVERIFIED },
        { "expired", TLQ_R_EXPIRED }, { "future", TLQ_R_ENVELOPE },
        { "nan", TLQ_R_COMMAND }
    };
    for (size_t i = 0; i < sizeof(cases)/sizeof(cases[0]); ++i) {
        assert(tlq_make_case(&q, cases[i].name, now, i + 2) == 0);
        r = tlq_validate_envelope(&q, now);
        r |= tl_evaluate(&q.token, &policy, q.header.execute_at_ns);
        assert((r & cases[i].reason) != 0); ++checks;
    }
    /* Work queued past the permit's expiry must be rejected on dequeue. */
    assert(tlq_make_case(&q, "healthy", now, 20) == 0);
    assert(tlq_validate_envelope(&q, q.header.expires_at_ns) == 0); ++checks;
    assert(tlq_validate_envelope(&q, q.header.expires_at_ns + 1) & TLQ_R_EXPIRED); ++checks;
    /* Fresh emit alone does not permit consumption before data availability. */
    q.header.emitted_ns = now - 57 * TLQ_MS;
    assert(tlq_validate_envelope(&q, now) & TLQ_R_ENVELOPE); ++checks;
    assert(tlq_make_case(&q, "healthy", now, 21) == 0);
    q.header.expires_at_ns = UINT64_MAX;
    assert(tlq_validate_envelope(&q, now) & TLQ_R_ENVELOPE); ++checks;
    assert(tlq_make_case(&q, "healthy", now, 22) == 0);
    q.header.command_bytes--;
    assert(tlq_validate_envelope(&q, now) & TLQ_R_ENVELOPE); ++checks;
    assert(tlq_make_case(&q, "healthy", now, 23) == 0);
    q.header.request_id = UINT64_C(0x100000000);
    assert(tlq_validate_envelope(&q, now) & TLQ_R_ENVELOPE); ++checks;
    assert(tlq_make_case(&q, "healthy", now, 24) == 0);
    q.header.execute_at_ns = now - 1;
    assert(tlq_validate_envelope(&q, now) & TLQ_R_ENVELOPE); ++checks;
    assert(tlq_make_case(&q, "healthy", now, 25) == 0);
    q.command.close_gripper = 2;
    assert(tlq_validate_envelope(&q, now) & TLQ_R_COMMAND); ++checks;
    assert(tlq_make_case(&q, "healthy", UINT64_MAX, 26) == -1); ++checks;
    assert(tlq_make_case(&q, "healthy", 0, 26) == -1); ++checks;
    assert(tlq_make_case(&q, "not-a-case", now, 26) == -1); ++checks;
    printf("{\"suite\":\"native_protocol_portable\",\"checks\":%u,"
           "\"passed\":true,\"qnx_ipc_tested\":false}\n", checks);
    return 0;
}
