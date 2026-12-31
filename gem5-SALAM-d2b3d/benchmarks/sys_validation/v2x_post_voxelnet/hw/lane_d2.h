#ifndef LANE_D2_H
#define LANE_D2_H
#include "hw_defines.h"

typedef struct {
    int s1_v; volatile int32_t *s1_out; int32_t s1_dd, s1_dim;
    int s2_v; volatile int32_t *s2_out; int32_t s2_lhs, s2_rhs;
    int s3_v; volatile int32_t *s3_out; int64_t s3_m;
    int s4_v; volatile int32_t *s4_out; int32_t s4_r;
} LaneD2;

static inline __attribute__((always_inline))
void lane_d2_tick(LaneD2 *L)
{
    *L->s4_out = L->s4_r;

    L->s4_v = L->s3_v; L->s4_out = L->s3_out;
    L->s4_r = (int32_t)(L->s3_m >> FRAC_BITS);

    L->s3_v = L->s2_v; L->s3_out = L->s2_out;
    L->s3_m = (int64_t)L->s2_lhs * L->s2_rhs;

    L->s2_v = L->s1_v; L->s2_out = L->s1_out;
    L->s2_lhs = FIXED_ONE + L->s1_dd; L->s2_rhs = L->s1_dim;
}

#endif /* LANE_D2_H */
