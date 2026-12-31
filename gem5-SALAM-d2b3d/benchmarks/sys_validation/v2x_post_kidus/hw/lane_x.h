#ifndef LANE_X_H
#define LANE_X_H
#include "hw_defines.h"

typedef struct {
    int s1_v; volatile int32_t *s1_out; int32_t s1_dx, s1_cx, s1_diag;
    int s2_v; volatile int32_t *s2_out; int64_t s2_m; int32_t s2_cx;
    int s3_v; volatile int32_t *s3_out; int32_t s3_r, s3_cx;
    int s4_v; volatile int32_t *s4_out; int32_t s4_o;
} LaneX;

static inline __attribute__((always_inline))
void lane_x_tick(LaneX *L)
{
    *L->s4_out = L->s4_o;

    L->s4_v = L->s3_v; L->s4_out = L->s3_out;
    L->s4_o = L->s3_r + L->s3_cx;

    L->s3_v = L->s2_v; L->s3_out = L->s2_out;
    L->s3_r = (int32_t)(L->s2_m >> FRAC_BITS); L->s3_cx = L->s2_cx;

    L->s2_v = L->s1_v; L->s2_out = L->s1_out;
    L->s2_m = (int64_t)L->s1_dx * L->s1_diag; L->s2_cx = L->s1_cx;
}

#endif /* LANE_X_H */
