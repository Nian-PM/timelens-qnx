/* TimeLens Omega — Joint Physical-Computational Admission ("When Motion Moves Deadlines").
 *
 * Pure integer, zero-allocation implementation matching compiler/joint_admission.py:
 *   - Prefix 0: PRIM_APPROACH_FAST     (cost=200ms, vision <= 18ms)
 *   - Prefix 1: PRIM_APPROACH_ELASTIC  (cost=350ms, vision <= 55ms OR tactile <= 40ms)
 *   - Prefix 2: PRIM_APPROACH_CAUTIOUS (cost=500ms, vision <= 95ms OR local tactile probe <= 45ms)
 *   - Prefix 3: PRIM_DECEL_BRAKE       (omission-closed local fallback)
 */

#include "tl_obligation.h"
#include "../primitives/generated_contracts.h"
#include <stddef.h>

typedef struct prefix_entry {
    uint16_t prefix_id;
    uint16_t prim_id;
    uint32_t vision_deadline_ms;
    uint32_t tactile_deadline_ms; /* 0 means no tactile disjunct */
    uint8_t  tactile_uses_probe;
} prefix_entry;

static const prefix_entry PREFIX_MENU[3] = {
    { 0u, TL_PRIM_APPROACH_FAST,     18u,  0u, 0u },
    { 1u, TL_PRIM_APPROACH_ELASTIC,  55u, 40u, 1u },
    { 2u, TL_PRIM_APPROACH_CAUTIOUS, 95u, 45u, 1u },
};

tl_admission_result tl_joint_admit(const tl_admission_request *req) {
    tl_admission_result res;
    res.admitted = 0u;
    res.used_tactile_probe = 0u;
    res.used_omission_fallback = 1u;
    res.reserved = 0u;
    res.selected_prefix_id = 3u;
    res.selected_prim_id = TL_PRIM_DECEL_BRAKE;
    res.effective_deadline_ms = 0u;
    res.slack_ms = 0;
    res.baseline_deadline_ms = PREFIX_MENU[0].vision_deadline_ms;

    if (!req) {
        return res;
    }

    uint32_t count = req->allow_elastic_prefix ? 3u : 1u;
    for (uint32_t i = 0; i < count; ++i) {
        const prefix_entry *p = &PREFIX_MENU[i];

        /* Disjunct 1: Vision evidence schedule */
        if (req->vision_available && req->vision_rt_ms <= p->vision_deadline_ms) {
            res.admitted = 1u;
            res.used_tactile_probe = 0u;
            res.used_omission_fallback = 0u;
            res.selected_prefix_id = p->prefix_id;
            res.selected_prim_id = p->prim_id;
            res.effective_deadline_ms = p->vision_deadline_ms;
            res.slack_ms = (int32_t)p->vision_deadline_ms - (int32_t)req->vision_rt_ms;
            return res;
        }

        /* Disjunct 2: Certified local tactile compliance probe schedule */
        if (p->tactile_deadline_ms > 0u &&
            req->allow_tactile_probe &&
            req->tactile_available &&
            req->tactile_rt_ms <= p->tactile_deadline_ms) {
            res.admitted = 1u;
            res.used_tactile_probe = p->tactile_uses_probe;
            res.used_omission_fallback = 0u;
            res.selected_prefix_id = p->prefix_id;
            res.selected_prim_id = (p->prefix_id == 2u) ? TL_PRIM_TACTILE_PROBE : p->prim_id;
            res.effective_deadline_ms = p->tactile_deadline_ms;
            res.slack_ms = (int32_t)p->tactile_deadline_ms - (int32_t)req->tactile_rt_ms;
            return res;
        }
    }

    return res;
}
