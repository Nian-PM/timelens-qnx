record!(Token {
    magic: u32,
    schema: u16,
    flags: u16,
    obs_min: u64,
    obs_max: u64,
    state_min: u64,
    state_max: u64,
    ids: [u32; 4],
    sources: u64
});
record!(Policy {
    age: u64,
    skew: u64,
    error: u64,
    required: u64,
    ids: [u32; 4]
});
record!(Evidence {
    generation: u64,
    sequence: u64,
    digest: u64,
    tag: u64,
    until: u64,
    predicate: u32,
    contract: u32,
    origin: u32,
    truth: u32,
    token: Token
});
record!(Slot {
    present: u8,
    truth: u8,
    reserved: u16,
    reason: u32,
    token_reasons: u32,
    origin: u32,
    generation: u64,
    sequence: u64,
    until: u64,
    observed: u64,
    digest: u64,
    provenance: Token
});
record!(Store {
    k0: u64,
    k1: u64,
    policy: Policy,
    trusted: u32,
    reserved: u32,
    slots: [Slot; 16]
});
pub const UNKNOWN: u8 = 2;

fn round([a, b, c, d]: &mut [u64; 4]) {
    *a = a.wrapping_add(*b);
    *b = b.rotate_left(13) ^ *a;
    *a = a.rotate_left(32);
    *c = c.wrapping_add(*d);
    *d = d.rotate_left(16) ^ *c;
    *a = a.wrapping_add(*d);
    *d = d.rotate_left(21) ^ *a;
    *c = c.wrapping_add(*b);
    *b = b.rotate_left(17) ^ *c;
    *c = c.rotate_left(32);
}
fn siphash_words(words: &[u64], final_byte_len: u8, k0: u64, k1: u64) -> u64 {
    let mut v = [
        k0 ^ 0x736f6d6570736575,
        k1 ^ 0x646f72616e646f6d,
        k0 ^ 0x6c7967656e657261,
        k1 ^ 0x7465646279746573,
    ];
    for &m in words {
        v[3] ^= m;
        round(&mut v);
        round(&mut v);
        v[0] ^= m;
    }
    let b = (final_byte_len as u64) << 56;
    v[3] ^= b;
    round(&mut v);
    round(&mut v);
    v[0] ^= b;
    v[2] ^= 255;
    for _ in 0..4 {
        round(&mut v);
    }
    v[0] ^ v[1] ^ v[2] ^ v[3]
}

pub fn tl_predicate_allowed_origin(predicate: u32) -> u32 {
    if predicate <= 2 {
        1
    } else if predicate <= 6 {
        2
    } else {
        0
    }
}

pub fn tl_evidence_compute_tag(e: &Evidence, k0: u64, k1: u64) -> u64 {
    // One-way SipHash-2-4 PRF subkey derivation per origin ("TLK0" / "TLK1" || origin_le32).
    let pair = |lo: u32, hi: u32| lo as u64 | ((hi as u64) << 32);
    let sk0 = siphash_words(&[pair(0x304b_4c54, e.origin)], 8, k0, k1);
    let sk1 = siphash_words(&[pair(0x314b_4c54, e.origin)], 8, k0, k1);
    // Fourteen little-endian SipHash words, excluding the tag itself.
    let t = &e.token;
    let words: [u64; 14] = [
        e.generation,
        e.sequence,
        e.digest,
        e.until,
        pair(e.predicate, e.contract),
        pair(e.origin, e.truth),
        pair(t.magic, t.schema as u32 | ((t.flags as u32) << 16)),
        t.obs_min,
        t.obs_max,
        t.state_min,
        t.state_max,
        pair(t.ids[0], t.ids[1]),
        pair(t.ids[2], t.ids[3]),
        t.sources,
    ];
    siphash_words(&words, 112, sk0, sk1)
}

// v1 tl_validate short-circuits malformed inputs before policy evaluation.
fn evaluate(t: &Token, p: &Policy, now: u64) -> u32 {
    if t.magic != 0x544c4e53
        || t.schema != 1
        || t.flags & 0xf001 != 0
        || t.obs_min > t.obs_max
        || t.state_min > t.state_max
        || t.sources == 0 && t.flags & 2 == 0
        || t.ids
            .iter()
            .enumerate()
            .any(|(i, &id)| id != 0 && t.flags & (4 << i) != 0)
    {
        return 1;
    }
    let mut r = u32::from(t.flags & 0x1ff);
    for i in 0..4 {
        if t.ids[i] != p.ids[i] {
            r |= 4 << i
        }
    }
    if p.required == 0 {
        r |= 8192
    }
    if t.sources & p.required != p.required {
        r |= 4096
    }
    if t.obs_max > now {
        r |= 1024
    }
    if now.saturating_sub(t.obs_min) > p.age {
        r |= 512
    }
    if t.state_max - t.state_min > p.skew {
        r |= 64
    }
    if t.state_min.abs_diff(now) > p.error || t.state_max.abs_diff(now) > p.error {
        r |= 2048
    }
    r
}

/// Returns the evidence and token reason masks, in that order.
pub fn tl_evidence_ingest(s: &mut Store, e: &Evidence, generation: u64, now: u64) -> (u32, u32) {
    let Some(slot) = s.slots.get_mut(e.predicate as usize) else {
        return (1, 0);
    };
    let mut r = 0;
    if e.generation != generation || generation == 0 {
        r |= 2
    }
    let allowed = tl_predicate_allowed_origin(e.predicate);
    if !e.origin.is_power_of_two()
        || e.origin & s.trusted == 0
        || e.contract != e.origin
        || allowed == 0
        || e.origin != allowed
    {
        r |= 8
    }
    if e.truth > 2 {
        r |= 16
    }
    if e.until == 0 || now > e.until {
        r |= 32
    }
    if tl_evidence_compute_tag(e, s.k0, s.k1) != e.tag {
        r |= 64
    }
    let token = evaluate(&e.token, &s.policy, now);
    if token != 0 {
        r |= 128
    }
    let current = slot.present != 0 && slot.generation == generation;
    if current && e.sequence <= slot.sequence {
        r |= 4
    }
    if r == 0 {
        *slot = Slot {
            present: 1,
            truth: e.truth as u8,
            reserved: slot.reserved,
            origin: e.origin,
            provenance: e.token,
            generation,
            sequence: e.sequence,
            until: e.until,
            observed: now,
            digest: e.digest,
            ..Default::default()
        };
    } else if !current {
        slot.truth = UNKNOWN;
        slot.reason = r;
        slot.token_reasons = token;
    }
    (r, token)
}
pub fn tl_evidence_query(s: &Store, predicate: u32, generation: u64, mask: u32, now: u64) -> u8 {
    let Some(x) = s.slots.get(predicate as usize) else {
        return UNKNOWN;
    };
    if generation == 0
        || x.present == 0
        || x.generation != generation
        || now > x.until
        || evaluate(&x.provenance, &s.policy, now) != 0
        || x.origin & mask != mask
        || x.truth > 1
    {
        UNKNOWN
    } else {
        x.truth
    }
}
