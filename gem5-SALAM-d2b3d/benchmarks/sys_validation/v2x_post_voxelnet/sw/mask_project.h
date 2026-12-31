// Real mask + projection kernel for the FS overlap benchmark.
//
// Pure C, fixed arrays (no std::vector / heap -- bare-metal AArch32 friendly),
// cosf/sinf from libm (linked via -lm). Same arithmetic as the calibrated
// float algorithm in gem5_replay/mask_project_algo.hpp:
//   mask    : threshold the score field, keep survivors
//   project : per survivor, 8-corner box -> rotate by yaw -> apply the 4x4
//             transform -> axis-aligned 2D bbox
//
// Reads the accelerator's Q16.16 output directly from DRAM (rows are
// [x y z d0 d1 d2 yaw prob], N_OUTPUT_FIELDS ints each), converting only the
// K survivors to float for projection. Since the FixedLatencyUnit writes
// zeros, K is ~0 here, so this measures the (dominant) mask scan faithfully;
// projection is under-exercised until real score values are injected.
#pragma once

#include <math.h>
#include <stdint.h>
#include <stddef.h>
#include "../defines.h"      // N_DETECTIONS, N_OUTPUT_FIELDS, CHUNK_SIZE, FRAC_BITS, FIXED_ONE

#ifndef PROB_FIELD
#define PROB_FIELD 7         // 8th output field is the fused sigmoid prob
#endif

// Q16.16 -> float
#define Q16_TO_F(x) ((float)(x) * (1.0f / (float)FIXED_ONE))

// Canonical unit-box corner template (matches box_utils::project_boxes_fused).
static const float mp_corner_tmpl[8][3] = {
    { 0.5f, -0.5f, -0.5f}, { 0.5f,  0.5f, -0.5f},
    {-0.5f,  0.5f, -0.5f}, {-0.5f, -0.5f, -0.5f},
    { 0.5f, -0.5f,  0.5f}, { 0.5f,  0.5f,  0.5f},
    {-0.5f,  0.5f,  0.5f}, {-0.5f, -0.5f,  0.5f},
};

// Projection scratch, sized for a full chunk of survivors (worst case K=chunk).
static float mp_out2d[CHUNK_SIZE * 4];    // [K][4]  (xmin,ymin,xmax,ymax)

// Sink so the compiler cannot discard the projection arithmetic.
volatile float mp_sink = 0.0f;

// Mask + project one chunk of the accelerator's Q16.16 output.
//   out       : base of the [N_DETECTIONS * N_OUTPUT_FIELDS] Q16.16 output
//   cav_chunk : chunk index within the CAV (0 .. CHUNKS_PER_CAV-1)
//   T         : 4x4 row-major transform (float)
//   is_hwl    : box dim ordering (1 = hwl)
//   thr_q16   : score threshold in Q16.16
// Returns K (survivors projected this chunk).
static int mask_project_chunk(const int32_t * out, int cav_chunk,
                              const float * T, int is_hwl, int32_t thr_q16) {
    int start = cav_chunk * CHUNK_SIZE;
    int n = N_DETECTIONS - start;
    if (n > CHUNK_SIZE) n = CHUNK_SIZE;

    int K = 0;
    float sink = 0.0f;
    for (int i = 0; i < n; i++) {
        const int32_t * box = out + (size_t)(start + i) * N_OUTPUT_FIELDS;
        if (box[PROB_FIELD] <= thr_q16) continue;   // mask: keep score > thr

        // survivor -> convert to float and project
        const float cx = Q16_TO_F(box[0]), cy = Q16_TO_F(box[1]), cz = Q16_TO_F(box[2]);
        const float d0 = Q16_TO_F(box[3]), d1 = Q16_TO_F(box[4]), d2 = Q16_TO_F(box[5]);
        const float heading = Q16_TO_F(box[6]);
        const float l = is_hwl ? d2 : d0;
        const float w = d1;
        const float h = is_hwl ? d0 : d2;
        const float cos_h = cosf(heading);
        const float sin_h = sinf(heading);

        // Closed-form AABB, exact (not an approximation) for any affine T
        // -- not dependent on T being pure translation like the current
        // g_transform. mp_corner_tmpl enumerates all 8 sign combinations
        // of (+-l/2, +-w/2, +-h/2); expanding the old per-corner
        // rotate-then-transform algebra shows each world axis is
        // T-applied-to-center plus a sum of three independently-signed
        // terms (one per box dimension), so its min/max over all 8
        // corners is exactly center +/- the L1 sum of |coefficient| *
        // half-extent -- replacing an 8-iteration loop (24 multiplies +
        // 8 transform applications) with 6 multiplies and no loop.
        const float center_x = T[0]*cx + T[1]*cy + T[2]*cz + T[3];
        const float center_y = T[4]*cx + T[5]*cy + T[6]*cz + T[7];

        const float Ax = T[0]*cos_h + T[1]*sin_h;   // coeff of +-l/2
        const float Bx = T[1]*cos_h - T[0]*sin_h;   // coeff of +-w/2
        const float Cx = T[2];                      // coeff of +-h/2
        const float Ay = T[4]*cos_h + T[5]*sin_h;
        const float By = T[5]*cos_h - T[4]*sin_h;
        const float Cy = T[6];

        const float half_x = 0.5f * (l*fabsf(Ax) + w*fabsf(Bx) + h*fabsf(Cx));
        const float half_y = 0.5f * (l*fabsf(Ay) + w*fabsf(By) + h*fabsf(Cy));

        float * p2 = mp_out2d + (size_t)K * 4;
        p2[0] = center_x - half_x;   // xmin
        p2[1] = center_y - half_y;   // ymin
        p2[2] = center_x + half_x;   // xmax
        p2[3] = center_y + half_y;   // ymax
        sink += p2[0];
        K++;
    }
    mp_sink += sink;
    return K;
}
