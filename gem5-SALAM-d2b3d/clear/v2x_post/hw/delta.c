#include "hw_defines.h"

/*
 * delta_to_boxes3d
 * ----------------
 * Processes one detection. Called once per detection by the TOP controller.
 *
 * which=0: reads DELTAS_A, writes OUTPUT_A
 * which=1: reads DELTAS_B, writes OUTPUT_B
 * ANCHORS is a single shared anchor class, loaded once and never changed.
 *
 * Input layout  (7 floats): [dx, dy, dz, dd0, dd1, dd2, dyaw]
 * Anchor layout (8 floats): [cx, cy, cz, d0,  d1,  d2,  yaw, diag]
 * Output layout (7 floats): [x,  y,  z,  d0,  d1,  d2,  yaw ]
 *
 * Formulas (HWL convention: d0=h, d1=w, d2=l):
 *   x   = dx   * diag + cx
 *   y   = dy   * diag + cy
 *   z   = dz   * d0   + cz
 *   d0  = (1 + dd0) * d0
 *   d1  = (1 + dd1) * d1
 *   d2  = (1 + dd2) * d2
 *   yaw = dyaw + yaw
 */
void delta_to_boxes3d(uint32_t which) {
    volatile float * deltas  = (float *)(which ? DELTAS_B : DELTAS_A);
    volatile float * anchors = (float *)ANCHORS;
    volatile float * out     = (float *)(which ? OUTPUT_B  : OUTPUT_A);

    float dx   = deltas[0];
    float dy   = deltas[1];
    float dz   = deltas[2];
    float dd0  = deltas[3];
    float dd1  = deltas[4];
    float dd2  = deltas[5];
    float dyaw = deltas[6];

    float cx   = anchors[0];
    float cy   = anchors[1];
    float cz   = anchors[2];
    float a_d0 = anchors[3];
    float a_d1 = anchors[4];
    float a_d2 = anchors[5];
    float yaw  = anchors[6];
    float diag = anchors[7];

    out[0] = dx   * diag + cx;
    out[1] = dy   * diag + cy;
    out[2] = dz   * a_d0 + cz;
    out[3] = (1.0f + dd0) * a_d0;
    out[4] = (1.0f + dd1) * a_d1;
    out[5] = (1.0f + dd2) * a_d2;
    out[6] = dyaw + yaw;
}