#ifndef LANE_YAW_H
#define LANE_YAW_H
#include "hw_defines.h"

typedef struct {
    int s1_v; volatile int32_t *s1_out; int32_t s1_dyaw, s1_yaw;
    int s2_v; volatile int32_t *s2_out; int32_t s2_o;
} LaneYaw;

static inline __attribute__((always_inline))
void lane_yaw_tick(LaneYaw *L)
{
    *L->s2_out = L->s2_o;

    L->s2_v = L->s1_v; L->s2_out = L->s1_out;
    L->s2_o = L->s1_dyaw + L->s1_yaw;
}

#endif /* LANE_YAW_H */
