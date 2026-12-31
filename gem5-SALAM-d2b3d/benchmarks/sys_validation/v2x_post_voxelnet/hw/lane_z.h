#ifndef LANE_Z_H
#define LANE_Z_H
#include "hw_defines.h"

typedef struct {
    int s1_v; volatile int32_t *s1_out; int32_t s1_dz, s1_cz, s1_d0;
    int s2_v; volatile int32_t *s2_out; int64_t s2_m; int32_t s2_cz;
    int s3_v; volatile int32_t *s3_out; int32_t s3_r, s3_cz;
    int s4_v; volatile int32_t *s4_out; int32_t s4_o;
} LaneZ;

static inline __attribute__((always_inline))
void lane_z_tick(LaneZ *L)
{
    *L->s4_out = L->s4_o;

    L->s4_v = L->s3_v; L->s4_out = L->s3_out;
    L->s4_o = L->s3_r + L->s3_cz;

    L->s3_v = L->s2_v; L->s3_out = L->s2_out;
    L->s3_r = (int32_t)(L->s2_m >> FRAC_BITS); L->s3_cz = L->s2_cz;

    L->s2_v = L->s1_v; L->s2_out = L->s1_out;
    L->s2_m = (int64_t)L->s1_dz * L->s1_d0; L->s2_cz = L->s1_cz;
}

#endif /* LANE_Z_H */
 