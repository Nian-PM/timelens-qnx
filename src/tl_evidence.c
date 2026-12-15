/* TimeLens Omega — Three-Valued Evidence Provenance Guard & Payload Binding.
 *
 * Embeds TimeLens v1's verified `tl_evaluate()` (`src/timelens.c`) + keyed
 * SipHash-2-4 payload/token binding. Any missing, stale, generation-mismatched,
 * replayed, untrusted-origin, tampered, or v1-token-failing evidence evaluates
 * strictly to TL_TRUTH_UNKNOWN and NEVER enables a conditional transition.
 */

#include "tl_obligation.h"
#include <string.h>

static uint64_t rotl64(uint64_t x, unsigned b) {
    return (x << b) | (x >> (64u - b));
}

#define SIPROUND()           \
    do {                     \
        v0 += v1;            \
        v1 = rotl64(v1, 13); \
        v1 ^= v0;            \
        v0 = rotl64(v0, 32); \
        v2 += v3;            \
        v3 = rotl64(v3, 16); \
        v3 ^= v2;            \
        v0 += v3;            \
        v3 = rotl64(v3, 21); \
        v3 ^= v0;            \
        v2 += v1;            \
        v1 = rotl64(v1, 17); \
        v1 ^= v2;            \
        v2 = rotl64(v2, 32); \
    } while (0)

static void put_le16(uint8_t *dst, uint16_t v) {
    dst[0] = (uint8_t)(v & 0xffu);
    dst[1] = (uint8_t)((v >> 8) & 0xffu);
}

static void put_le32(uint8_t *dst, uint32_t v) {
    dst[0] = (uint8_t)(v & 0xffu);
    dst[1] = (uint8_t)((v >> 8) & 0xffu);
    dst[2] = (uint8_t)((v >> 16) & 0xffu);
    dst[3] = (uint8_t)((v >> 24) & 0xffu);
}

static void put_le64(uint8_t *dst, uint64_t v) {
    for (unsigned i = 0; i < 8u; ++i) {
        dst[i] = (uint8_t)((v >> (8u * i)) & 0xffu);
    }
}

static uint64_t get_le64(const uint8_t *src) {
    uint64_t v = 0;
    for (unsigned i = 0; i < 8u; ++i) {
        v |= ((uint64_t)src[i]) << (8u * i);
    }
    return v;
}

static uint64_t siphash24(const uint8_t *in, size_t inlen, uint64_t k0, uint64_t k1) {
    uint64_t v0 = UINT64_C(0x736f6d6570736575) ^ k0;
    uint64_t v1 = UINT64_C(0x646f72616e646f6d) ^ k1;
    uint64_t v2 = UINT64_C(0x6c7967656e657261) ^ k0;
    uint64_t v3 = UINT64_C(0x7465646279746573) ^ k1;

    size_t full_blocks = inlen / 8u;
    for (size_t i = 0; i < full_blocks; ++i) {
        uint64_t m = get_le64(in + i * 8u);
        v3 ^= m;
        SIPROUND();
        SIPROUND();
        v0 ^= m;
    }

    uint64_t b = ((uint64_t)(inlen & 0xffu)) << 56;
    const uint8_t *tail = in + full_blocks * 8u;
    switch (inlen & 7u) {
    case 7: b |= ((uint64_t)tail[6]) << 48; /* fallthrough */
    case 6: b |= ((uint64_t)tail[5]) << 40; /* fallthrough */
    case 5: b |= ((uint64_t)tail[4]) << 32; /* fallthrough */
    case 4: b |= ((uint64_t)tail[3]) << 24; /* fallthrough */
    case 3: b |= ((uint64_t)tail[2]) << 16; /* fallthrough */
    case 2: b |= ((uint64_t)tail[1]) << 8;  /* fallthrough */
    case 1: b |= ((uint64_t)tail[0]);       /* fallthrough */
    case 0: break;
    }

    v3 ^= b;
    SIPROUND();
    SIPROUND();
    v0 ^= b;

    v2 ^= 0xffu;
    SIPROUND();
    SIPROUND();
    SIPROUND();
    SIPROUND();

    return v0 ^ v1 ^ v2 ^ v3;
}

uint64_t tl_evidence_compute_tag_subkey(const tl_evidence *ev, uint64_t subkey0, uint64_t subkey1) {
    if (!ev) {
        return 0;
    }
    uint8_t buf[112];
    put_le64(buf + 0,  ev->generation);
    put_le64(buf + 8,  ev->sequence);
    put_le64(buf + 16, ev->payload_digest);
    put_le64(buf + 24, ev->valid_until_ns);
    put_le32(buf + 32, ev->predicate);
    put_le32(buf + 36, ev->provenance_contract);
    put_le32(buf + 40, ev->trusted_origin);
    put_le32(buf + 44, ev->truth_value);

    /* Serialize embedded 64B v1 tl_token deterministically */
    const tl_token *t = &ev->provenance;
    put_le32(buf + 48,  t->magic);
    put_le16(buf + 52,  t->schema);
    put_le16(buf + 54,  t->flags);
    put_le64(buf + 56,  t->obs_min_ns);
    put_le64(buf + 64,  t->obs_max_ns);
    put_le64(buf + 72,  t->state_min_ns);
    put_le64(buf + 80,  t->state_max_ns);
    put_le32(buf + 88,  t->calib_id);
    put_le32(buf + 92,  t->session_epoch);
    put_le32(buf + 96,  t->clock_domain);
    put_le32(buf + 100, t->config_domain);
    put_le64(buf + 104, t->source_mask);

    return siphash24(buf, sizeof(buf), subkey0, subkey1);
}

uint32_t tl_predicate_allowed_origin(uint32_t predicate) {
    if (predicate <= TL_PRED_MODE_OBSTRUCTED) {
        return TL_ORIGIN_VISION;
    }
    if (predicate <= TL_PRED_VISION_AVAILABLE) {
        return TL_ORIGIN_TACTILE;
    }
    return TL_ORIGIN_UNTRUSTED;
}

uint64_t tl_evidence_compute_tag(const tl_evidence *ev, uint64_t key0, uint64_t key1) {
    if (!ev) {
        return 0;
    }
    /* One-way SipHash-2-4 PRF subkey derivation per origin (non-invertible,
     * replacing reversible XOR-with-public-salt). */
    uint8_t kbuf0[8], kbuf1[8];
    put_le32(kbuf0 + 0, UINT32_C(0x304b4c54)); /* "TLK0" */
    put_le32(kbuf0 + 4, ev->trusted_origin);
    put_le32(kbuf1 + 0, UINT32_C(0x314b4c54)); /* "TLK1" */
    put_le32(kbuf1 + 4, ev->trusted_origin);
    uint64_t sk0 = siphash24(kbuf0, sizeof(kbuf0), key0, key1);
    uint64_t sk1 = siphash24(kbuf1, sizeof(kbuf1), key0, key1);
    return tl_evidence_compute_tag_subkey(ev, sk0, sk1);
}

void tl_evidence_store_init(tl_evidence_store *store,
                            const tl_policy *policy,
                            uint32_t trusted_origin_mask,
                            uint64_t key0,
                            uint64_t key1) {
    if (!store) {
        return;
    }
    memset(store, 0, sizeof(*store));
    store->key0 = key0;
    store->key1 = key1;
    store->trusted_origin_mask = trusted_origin_mask;
    if (policy) {
        store->token_policy = *policy;
    } else {
        tl_default_policy(&store->token_policy);
    }
    for (uint32_t i = 0; i < TL_MAX_PREDICATES; ++i) {
        store->slots[i].truth = (uint8_t)TL_TRUTH_UNKNOWN;
        store->slots[i].last_reason = TL_EV_MISSING;
    }
}

void tl_evidence_store_reset_gen(tl_evidence_store *store) {
    if (!store) {
        return;
    }
    for (uint32_t i = 0; i < TL_MAX_PREDICATES; ++i) {
        memset(&store->slots[i], 0, sizeof(store->slots[i]));
        store->slots[i].truth = (uint8_t)TL_TRUTH_UNKNOWN;
        store->slots[i].last_reason = TL_EV_MISSING;
    }
}

uint32_t tl_evidence_ingest(tl_evidence_store *store,
                            const tl_evidence *ev,
                            uint64_t active_generation,
                            uint64_t now_ns,
                            uint32_t *out_token_reasons) {
    if (out_token_reasons) {
        *out_token_reasons = 0;
    }
    if (!store || !ev) {
        return TL_EV_BAD_PREDICATE;
    }
    if (ev->predicate >= TL_MAX_PREDICATES) {
        return TL_EV_BAD_PREDICATE;
    }

    uint32_t reasons = TL_EV_OK;

    /* 1. Generation binding prevents cross-plan evidence laundering */
    if (ev->generation != active_generation || active_generation == 0u) {
        reasons |= TL_EV_GEN_MISMATCH;
    }

    /* 2. Strict origin authorization + immutable predicate-to-origin authority:
     * require single authorized origin bit, provenance_contract == trusted_origin,
     * AND trusted_origin must match the kernel's fixed owner for ev->predicate! */
    uint32_t allowed_origin = tl_predicate_allowed_origin(ev->predicate);
    if (ev->trusted_origin == TL_ORIGIN_UNTRUSTED ||
        (ev->trusted_origin & (ev->trusted_origin - 1u)) != 0u ||
        (ev->trusted_origin & store->trusted_origin_mask) == 0u ||
        ev->provenance_contract != ev->trusted_origin ||
        allowed_origin == TL_ORIGIN_UNTRUSTED ||
        ev->trusted_origin != allowed_origin) {
        reasons |= TL_EV_UNTRUSTED_ORIG;
    }

    /* 3. Three-valued truth domain check */
    if (ev->truth_value > TL_TRUTH_UNKNOWN) {
        reasons |= TL_EV_BAD_TRUTH_DOM;
    }

    /* 4. Explicit evidence expiry check */
    if (ev->valid_until_ns == 0u || now_ns > ev->valid_until_ns) {
        reasons |= TL_EV_EXPIRED;
    }

    /* 5. Keyed SipHash-2-4 binding tag (prevents payload/token substitution) */
    uint64_t expected_tag = tl_evidence_compute_tag(ev, store->key0, store->key1);
    if (expected_tag != ev->integrity_tag) {
        reasons |= TL_EV_INTEGRITY_FAIL;
    }

    /* 6. Embedded TimeLens v1 64-byte flat-semilattice provenance check */
    uint32_t tok_r = tl_evaluate(&ev->provenance, &store->token_policy, now_ns);
    if (out_token_reasons) {
        *out_token_reasons = tok_r;
    }
    if (tok_r != 0u) {
        reasons |= TL_EV_TOKEN_FAIL;
    }

    /* 7. Strict monotonic per-predicate sequence (anti-replay) */
    tl_evidence_slot *slot = &store->slots[ev->predicate];
    if (slot->present && slot->generation == active_generation && ev->sequence <= slot->sequence) {
        reasons |= TL_EV_SEQ_ROLLBACK;
    }

    if (reasons != TL_EV_OK) {
        /* Never store TRUE/FALSE on failure; preserve existing valid evidence or record UNKNOWN */
        if (!slot->present || slot->generation != active_generation) {
            slot->truth = (uint8_t)TL_TRUTH_UNKNOWN;
            slot->last_reason = reasons;
            slot->token_reasons = tok_r;
        }
        return reasons;
    }

    /* Valid authenticated evidence: commit into slot, retaining provenance token
     * for query-time v1 policy re-evaluation (P1 #5) and storing ONLY verified origin (P1 #6). */
    slot->present = 1u;
    slot->truth = (uint8_t)ev->truth_value;
    slot->last_reason = TL_EV_OK;
    slot->token_reasons = 0u;
    slot->origin_mask = ev->trusted_origin;
    slot->generation = ev->generation;
    slot->sequence = ev->sequence;
    slot->valid_until_ns = ev->valid_until_ns;
    slot->observed_at_ns = now_ns;
    slot->payload_digest = ev->payload_digest;
    slot->provenance = ev->provenance;
    return TL_EV_OK;
}

uint8_t tl_evidence_query(const tl_evidence_store *store,
                          uint32_t predicate,
                          uint64_t active_generation,
                          uint32_t required_contract_mask,
                          uint64_t now_ns) {
    if (!store || predicate >= TL_MAX_PREDICATES || active_generation == 0u) {
        return (uint8_t)TL_TRUTH_UNKNOWN;
    }
    const tl_evidence_slot *slot = &store->slots[predicate];
    if (!slot->present) {
        return (uint8_t)TL_TRUTH_UNKNOWN;
    }
    if (slot->generation != active_generation) {
        return (uint8_t)TL_TRUTH_UNKNOWN;
    }
    if (now_ns > slot->valid_until_ns) {
        return (uint8_t)TL_TRUTH_UNKNOWN;
    }
    /* P1 #5: Re-evaluate embedded v1 tl_token against policy at decision time!
     * Cached evidence can NEVER outlive max_obs_age_ns or max_target_error_ns. */
    if (tl_evaluate(&slot->provenance, &store->token_policy, now_ns) != 0u) {
        return (uint8_t)TL_TRUTH_UNKNOWN;
    }
    /* P1 #6: Strictly require verified origin to satisfy required contract mask */
    if (required_contract_mask != 0u &&
        (slot->origin_mask & required_contract_mask) != required_contract_mask) {
        return (uint8_t)TL_TRUTH_UNKNOWN;
    }
    if (slot->truth != TL_TRUTH_FALSE && slot->truth != TL_TRUTH_TRUE) {
        return (uint8_t)TL_TRUTH_UNKNOWN;
    }
    return slot->truth;
}
