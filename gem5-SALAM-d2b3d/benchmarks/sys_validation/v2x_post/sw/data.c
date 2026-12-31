#include "data.h"

/*
 * 4 test detections, one shared anchor class.
 * Anchor: cx=0, cy=0, cz=-1, d0=2, d1=3, d2=4, yaw=0, diag=5
 * (d1=3, d2=4 → diag = sqrt(9+16) = 5.0 exactly)
 *
 * Delta layout per row: [dx, dy, dz, dd0, dd1, dd2, dyaw]
 */
const float delta_data[N_DETECTIONS * N_DELTA_FIELDS] = {
    /* det 0 — zero deltas: output == anchor centre / dims */
     0.0f,  0.0f,  0.0f,  0.0f,  0.0f,  0.0f,  0.0f,
    /* det 1 — pure x/y translation */
     0.2f,  0.4f,  0.0f,  0.0f,  0.0f,  0.0f,  0.0f,
    /* det 2 — z translation + dimension scaling */
     0.0f,  0.0f,  0.5f,  0.1f,  0.2f,  0.3f,  0.0f,
    /* det 3 — negative translation + yaw rotation */
    -0.1f,  0.2f, -0.3f,  0.0f,  0.0f,  0.0f,  0.785f,
};

/*
 * Single shared anchor: [cx, cy, cz, d0(h), d1(w), d2(l), yaw, diag]
 */
const float anchor_data[N_ANCHOR_FIELDS] = {
    0.0f, 0.0f, -1.0f, 2.0f, 3.0f, 4.0f, 0.0f, 5.0f,
};

/*
 * Raw classification logits, one per detection. Sigmoid is applied on the
 * CPU concurrently with the delta_to_boxes3d accelerator run.
 */
const float psm_data[N_DETECTIONS] = {
    0.0f, 2.0f, -1.5f, 5.0f,
};
