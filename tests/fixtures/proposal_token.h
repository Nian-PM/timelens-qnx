/* Archived proposal excerpt. Intentionally not production code.
 * Source: uploaded 人工智能方案深度评估 - Google Gemini_raw.md
 * Used only to reproduce counterexamples against the proposed claims. */
#ifndef TIMELENS_ABI_H
#define TIMELENS_ABI_H

#include <stdint.h>
#include <stdbool.h>

#define TL_MAGIC              0x544C4E53u /* "TLNS" */
#define TL_SCHEMA_VER         1u
#define TL_IOMGR_ID           0x544Cu     /* _IO_MSG mgrid */

/* 血缘状态与异常标志位 */
#define TL_FLAG_CACHED           (1u << 0) /* 经过中间缓存重发 */
#define TL_FLAG_RETIMESTAMPED    (1u << 1) /* 业务层时间戳被重写，与 t_state 脱节 */
#define TL_FLAG_INTERPOLATED     (1u << 2) /* 经过历史区间合法插值 */
#define TL_FLAG_EXTRAPOLATED     (1u << 3) /* 经过运动学前向预测 */
#define TL_FLAG_CALIB_CONFLICT   (1u << 4) /* 跨标定版本混用（平坦半格顶元） */
#define TL_FLAG_SESSION_CONFLICT (1u << 5) /* 跨重启会话脏数据混用 */
#define TL_FLAG_UNVERIFIED_GAP   (1u << 6) /* 链路经过未接入节点或丢记录，证据不完整 */

/* 严格 64 字节（1 Cache Line），所有字段自然对齐，0 隐式填充 */
typedef struct __attribute__((aligned(64))) {
    uint32_t magic;          /* [0..3]   0x544C4E53 */
    uint16_t schema_ver;     /* [4..5]   协议版本 = 1 */
    uint16_t flags;          /* [6..7]   TL_FLAG_* 位集合 */
    uint64_t t_obs_min_ns;   /* [8..15]  上游原始物理采样的最早 CLOCK_MONOTONIC 纳秒 */
    uint64_t t_obs_max_ns;   /* [16..23] 上游原始物理采样的最晚 CLOCK_MONOTONIC 纳秒 */
    uint64_t t_state_min_ns; /* [24..31] 输入数据所表征的最早物理世界时刻 */
    uint64_t t_state_max_ns; /* [32..39] 输入数据所表征的最晚物理世界时刻 */
    uint64_t t_emit_ns;      /* [40..47] 当前消息发出时刻 */
    uint32_t calib_id;       /* [48..51] 完整32位标定版本号（零掩码碰撞） */
    uint32_t session_epoch;  /* [52..55] 采集会话纪元号 */
    uint32_t span_id;        /* [56..59] 当前节点生成的唯一事件ID，关联 SHM 边表与 TraceEvent */
    uint16_t src_mask;       /* [60..61] 参与融合的物理源位图（最多16路传感器） */
    uint16_t hop_count;      /* [62..63] 最大传播跳数 */
} tl_token_t;

_Static_assert(sizeof(tl_token_t) == 64, "tl_token_t must occupy exactly 64 bytes");

/* O(1) 平坦半格合并算子：零动态分配、无碰撞、保留双时间轴语义 */
static inline tl_token_t tl_token_merge(const tl_token_t *a, const tl_token_t *b,
                                        uint64_t now_ns, uint32_t new_span_id) {
    tl_token_t out;
    if (!a || !b || a->magic != TL_MAGIC || b->magic != TL_MAGIC) {
        out = (tl_token_t){ .magic = TL_MAGIC, .schema_ver = TL_SCHEMA_VER,
                            .flags = TL_FLAG_UNVERIFIED_GAP, .t_emit_ns = now_ns,
                            .span_id = new_span_id };
        return out;
    }
    out.magic          = TL_MAGIC;
    out.schema_ver     = TL_SCHEMA_VER;
    out.flags          = (uint16_t)(a->flags | b->flags);
    out.t_obs_min_ns   = (a->t_obs_min_ns < b->t_obs_min_ns) ? a->t_obs_min_ns : b->t_obs_min_ns;
    out.t_obs_max_ns   = (a->t_obs_max_ns > b->t_obs_max_ns) ? a->t_obs_max_ns : b->t_obs_max_ns;
    out.t_state_min_ns = (a->t_state_min_ns < b->t_state_min_ns) ? a->t_state_min_ns : b->t_state_min_ns;
    out.t_state_max_ns = (a->t_state_max_ns > b->t_state_max_ns) ? a->t_state_max_ns : b->t_state_max_ns;
    out.t_emit_ns      = now_ns;
    out.calib_id       = a->calib_id;
    if (a->calib_id != b->calib_id) {
        out.flags |= TL_FLAG_CALIB_CONFLICT;
    }
    out.session_epoch  = a->session_epoch;
    if (a->session_epoch != b->session_epoch) {
        out.flags |= TL_FLAG_SESSION_CONFLICT;
    }
    out.span_id        = new_span_id;
    out.src_mask       = (uint16_t)(a->src_mask | b->src_mask);
    out.hop_count      = (uint16_t)(((a->hop_count > b->hop_count) ? a->hop_count : b->hop_count) + 1u);
    return out;
}
#endif
