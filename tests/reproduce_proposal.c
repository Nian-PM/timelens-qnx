/* Compile and execute the attached proposal's actual token implementation. */
#include "fixtures/proposal_token.h"
#include <stdio.h>
#include <string.h>

int main(void) {
    tl_token_t a = {.magic=TL_MAGIC, .schema_ver=TL_SCHEMA_VER,
        .t_obs_min_ns=100, .t_obs_max_ns=100,
        .t_state_min_ns=100, .t_state_max_ns=100,
        .t_emit_ns=120, .calib_id=3, .session_epoch=1,
        .span_id=7, .src_mask=1, .hop_count=10};
    tl_token_t b = a;
    b.calib_id=19; b.hop_count=0;
    tl_token_t ab=tl_token_merge(&a,&b,120,7);
    tl_token_t ba=tl_token_merge(&b,&a,120,7);
    printf("COMMUTATIVITY equal=%s ab.calib=%u ba.calib=%u\n",
            memcmp(&ab,&ba,sizeof(ab))==0?"true":"false",ab.calib_id,ba.calib_id);
    tl_token_t aa=tl_token_merge(&a,&a,120,7);
    printf("IDEMPOTENCE equal=%s input.hop=%u output.hop=%u\n",
            memcmp(&a,&aa,sizeof(a))==0?"true":"false",a.hop_count,aa.hop_count);
    b.calib_id=3;
    tl_token_t c=b;
    ab=tl_token_merge(&a,&b,120,7);
    tl_token_t lhs=tl_token_merge(&ab,&c,120,7);
    tl_token_t bc=tl_token_merge(&b,&c,120,7);
    tl_token_t rhs=tl_token_merge(&a,&bc,120,7);
    printf("ASSOCIATIVITY equal=%s lhs.hop=%u rhs.hop=%u\n",
            memcmp(&lhs,&rhs,sizeof(lhs))==0?"true":"false",lhs.hop_count,rhs.hop_count);
    a.schema_ver=99;
    tl_token_t wrong_schema=tl_token_merge(&a,&b,120,7);
    printf("UNSUPPORTED_SCHEMA input=%u output=%u unverified=%s\n",
            a.schema_ver,wrong_schema.schema_ver,
            (wrong_schema.flags&TL_FLAG_UNVERIFIED_GAP)?"true":"false");
    a.schema_ver=1; a.hop_count=65535;
    tl_token_t wrapped=tl_token_merge(&a,&b,120,7);
    printf("HOP_OVERFLOW input=%u output=%u\n",a.hop_count,wrapped.hop_count);
    return 0;
}
