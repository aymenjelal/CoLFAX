#include "lane_x.h"
#include "lane_y.h"
#include "lane_z.h"
#include "lane_d0.h"
#include "lane_d1.h"
#include "lane_d2.h"
#include "lane_yaw.h"

/*
 * delta_to_boxes3d
 *
 * All 7 lane S1 fetches are merged into one if(fetch) block so LLVM
 * generates a single conditional branch per iteration instead of 7.
 * Pipeline depths: X/Y/Z = 4 stages, D0/D1/D2 = 4 stages, Yaw = 2 stages.
 *
 * Each lane carries a volatile int32_t* through its pipeline registers
 * instead of an index. The write becomes *s_out = value — a store to a
 * phi-carried pointer — eliminating the mul(idx,7)+add(k) address chain
 * that was the per-iteration bottleneck in block %118.
 *
 * The one mul(in_idx, 7) to form the base pointer lives in the fetch block
 * (%69) which only runs N times, and is parallel with the SPM index adds.
 */

void delta_to_boxes3d(uint32_t N) {
    volatile int32_t *del = (int32_t *)DELTAS;
    volatile int32_t *anc = (int32_t *)ANCHORS;
    volatile int32_t *out = (int32_t *)OUTPUT;

    /* Point all pipeline registers at slot 0 so early warm-up writes are
       safe (they write 0 to slot 0, which the real result overwrites). */
    LaneX   lx   = {0}; lx.s1_out = lx.s2_out = lx.s3_out = lx.s4_out = out + 0;
    LaneY   ly   = {0}; ly.s1_out = ly.s2_out = ly.s3_out = ly.s4_out = out + 1;
    LaneZ   lz   = {0}; lz.s1_out = lz.s2_out = lz.s3_out = lz.s4_out = out + 2;
    LaneD0  ld0  = {0}; ld0.s1_out = ld0.s2_out = ld0.s3_out = ld0.s4_out = out + 3;
    LaneD1  ld1  = {0}; ld1.s1_out = ld1.s2_out = ld1.s3_out = ld1.s4_out = out + 4;
    LaneD2  ld2  = {0}; ld2.s1_out = ld2.s2_out = ld2.s3_out = ld2.s4_out = out + 5;
    LaneYaw lyaw = {0}; lyaw.s1_out = lyaw.s2_out = out + 6;

    uint32_t in_idx = 0;
    uint32_t anchor_idx = 0;
    uint32_t delta_idx = 0;

    #pragma nounroll
    for (uint32_t cycle = 0; cycle < N + 3; cycle++) {
        int fetch = (int)(in_idx < N);

        if (fetch) {
            volatile int32_t *base = out + in_idx * 7;
            int32_t diag = anc[anchor_idx + 7];
            int32_t d0   = anc[anchor_idx + 3];
            lx.s1_v = 1; lx.s1_out = base + 0;
            lx.s1_dx   = del[delta_idx + 0]; lx.s1_cx   = anc[anchor_idx + 0]; lx.s1_diag = diag;
            ly.s1_v = 1; ly.s1_out = base + 1;
            ly.s1_dy   = del[delta_idx + 1]; ly.s1_cy   = anc[anchor_idx + 1]; ly.s1_diag = diag;
            lz.s1_v = 1; lz.s1_out = base + 2;
            lz.s1_dz   = del[delta_idx + 2]; lz.s1_cz   = anc[anchor_idx + 2]; lz.s1_d0   = d0;
            ld0.s1_v = 1; ld0.s1_out = base + 3;
            ld0.s1_dd  = del[delta_idx + 3]; ld0.s1_dim = d0;
            ld1.s1_v = 1; ld1.s1_out = base + 4;
            ld1.s1_dd  = del[delta_idx + 4]; ld1.s1_dim = anc[anchor_idx + 4];
            ld2.s1_v = 1; ld2.s1_out = base + 5;
            ld2.s1_dd  = del[delta_idx + 5]; ld2.s1_dim = anc[anchor_idx + 5];
            lyaw.s1_v = 1; lyaw.s1_out = base + 6;
            lyaw.s1_dyaw = del[delta_idx + 6]; lyaw.s1_yaw = anc[anchor_idx + 6];

            in_idx++; anchor_idx += 8; delta_idx += 7;
        } else {
            lx.s1_v = ly.s1_v = lz.s1_v = ld0.s1_v = ld1.s1_v = ld2.s1_v = lyaw.s1_v = 0;
        }

        lane_x_tick  (&lx);
        lane_y_tick  (&ly);
        lane_z_tick  (&lz);
        lane_d0_tick (&ld0);
        lane_d1_tick (&ld1);
        lane_d2_tick (&ld2);
        lane_yaw_tick(&lyaw);
    }
}
