#ifndef TIMELENS_NATIVE_PROTOCOL_H
#define TIMELENS_NATIVE_PROTOCOL_H

/* Local same-ABI demonstration protocol. This is not a network encoding.
 * Three send IOVs: header, token, command. The fixed 48-byte header also gives
 * the first receive IOV enough space for a QNX 8 pulse (checked in native.c).
 */
#include "timelens.h"
#include <stdint.h>

#define TLQ_SERVICE "timelens-smoke-v1"
#define TLQ_TYPE UINT16_C(0x544c)
#define TLQ_VERSION UINT16_C(1)
#define TLQ_MS UINT64_C(1000000)
#define TLQ_MAX_FUTURE_NS (100 * TLQ_MS)

enum tlq_reason {
    TLQ_R_ENVELOPE = 1u << 24,
    TLQ_R_EXPIRED  = 1u << 25,
    TLQ_R_REPLAY   = 1u << 26,
    TLQ_R_COMMAND  = 1u << 27
};

typedef struct tlq_header {
    uint16_t type;
    uint16_t version;
    uint32_t total_bytes;
    uint64_t request_id;
    uint64_t emitted_ns;
    uint64_t execute_at_ns;
    uint64_t expires_at_ns;
    uint32_t command_bytes;
    uint32_t reserved;
} tlq_header;

typedef struct tlq_command {
    double target_world_x_m;
    double target_world_y_m;
    uint32_t close_gripper;
    uint32_t reserved;
} tlq_command;

typedef struct tlq_request {
    tlq_header header;
    tl_token token;
    tlq_command command;
} tlq_request;

typedef struct tlq_reply {
    uint32_t version;
    uint32_t bytes;
    uint64_t request_id;
    uint64_t decision_ns;
    uint32_t reasons;
    uint32_t simulated_commit;
    uint64_t simulated_commit_count;
    uint64_t core_eval_cycles;
    uint32_t trace_errors;
    uint32_t reserved;
} tlq_reply;

_Static_assert(sizeof(tlq_header) == 48, "unexpected header layout");
_Static_assert(sizeof(tlq_command) == 24, "unexpected command layout");
_Static_assert(sizeof(tlq_request) == 136, "unexpected request layout");
_Static_assert(sizeof(tlq_reply) == 56, "unexpected reply layout");
_Static_assert(offsetof(tlq_request, token) == sizeof(tlq_header),
               "padding between header and token breaks IOV layout");
_Static_assert(offsetof(tlq_request, command) == sizeof(tlq_header) + sizeof(tl_token),
               "padding between token and command breaks IOV layout");
_Static_assert(sizeof(tlq_request) == sizeof(tlq_header) + sizeof(tl_token) + sizeof(tlq_command),
               "trailing request padding breaks wire length");

uint32_t tlq_validate_envelope(const tlq_request *request, uint64_t now_ns);
/* Creates synthetic data for a transport smoke test. It does not read cameras
 * or claim that a physical transform was executed. Names are documented below.
 */
int tlq_make_case(tlq_request *out, const char *name, uint64_t now_ns,
                  uint64_t request_id);

#endif
