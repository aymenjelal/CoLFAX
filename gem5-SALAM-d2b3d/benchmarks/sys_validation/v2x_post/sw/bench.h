#ifndef DEFINES
#include "../defines.h"
#endif

#include <math.h>

volatile int stage;

#include "data.h"

typedef struct {
    float * deltas;   // [N_DETECTIONS * N_DELTA_FIELDS]
    float * anchors;  // [N_ANCHOR_FIELDS] — single shared anchor class
    float * output;   // [N_DETECTIONS * N_OUTPUT_FIELDS]
    float * check;    // [N_DETECTIONS * N_OUTPUT_FIELDS]

    float * psm;        // [N_DETECTIONS] raw classification logits
    float * prob;       // [N_DETECTIONS] CPU writes sigmoid(psm) here
    float * prob_check; // [N_DETECTIONS] reference sigmoid values
} delta_struct;

/*
 * genData — copy test inputs into DRAM buffers and compute expected output
 * using a CPU reference so the check values are always consistent with the
 * same floating-point operations the accelerator will perform.
 */
void genData(delta_struct * d) {
    int i;

    for (i = 0; i < N_DETECTIONS * N_DELTA_FIELDS; i++)
        d->deltas[i] = delta_data[i];

    for (i = 0; i < N_ANCHOR_FIELDS; i++)
        d->anchors[i] = anchor_data[i];

    // CPU reference: single anchor applied to all detections
    float cx   = d->anchors[0];
    float cy   = d->anchors[1];
    float cz   = d->anchors[2];
    float a_d0 = d->anchors[3];
    float a_d1 = d->anchors[4];
    float a_d2 = d->anchors[5];
    float yaw  = d->anchors[6];
    float diag = d->anchors[7];

    for (i = 0; i < N_DETECTIONS; i++) {
        float dx   = d->deltas[i * 7 + 0];
        float dy   = d->deltas[i * 7 + 1];
        float dz   = d->deltas[i * 7 + 2];
        float dd0  = d->deltas[i * 7 + 3];
        float dd1  = d->deltas[i * 7 + 4];
        float dd2  = d->deltas[i * 7 + 5];
        float dyaw = d->deltas[i * 7 + 6];

        d->check[i * 7 + 0] = dx   * diag + cx;
        d->check[i * 7 + 1] = dy   * diag + cy;
        d->check[i * 7 + 2] = dz   * a_d0 + cz;
        d->check[i * 7 + 3] = (1.0f + dd0) * a_d0;
        d->check[i * 7 + 4] = (1.0f + dd1) * a_d1;
        d->check[i * 7 + 5] = (1.0f + dd2) * a_d2;
        d->check[i * 7 + 6] = dyaw + yaw;
    }

    // Classification logits + sigmoid reference (computed on CPU, same
    // formula main.cpp uses while the accelerator runs concurrently).
    for (i = 0; i < N_DETECTIONS; i++) {
        d->psm[i]        = psm_data[i];
        d->prob_check[i] = 1.0f / (1.0f + expf(-psm_data[i]));
    }
}
