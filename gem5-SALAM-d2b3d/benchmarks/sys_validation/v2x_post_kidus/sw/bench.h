#ifndef DEFINES
#include "../defines.h"
#endif

#include <math.h>

volatile int stage;

#include "data.h"

typedef struct {
    int32_t * deltas;   // [N_DETECTIONS * N_DELTA_FIELDS]  Q16.16
    int32_t * anchors;  // [N_DETECTIONS * N_ANCHOR_FIELDS] Q16.16
    int32_t * output;   // [N_DETECTIONS * N_OUTPUT_FIELDS] Q16.16
    int32_t * check;    // [N_DETECTIONS * N_OUTPUT_FIELDS] Q16.16 reference

    float * psm;        // [N_DETECTIONS] raw classification logits
    float * prob;       // [N_DETECTIONS] CPU writes sigmoid(psm) here
    float * prob_check; // [N_DETECTIONS] reference sigmoid values
} delta_struct;

/*
 * genData — populate DRAM buffers and (under CHECK) compute the
 * per-detection Q16.16 reference, mirroring the exact fixed-point
 * arithmetic the hardware pipelines perform.
 */
void genData(delta_struct * d) {
    int i;

    for (i = 0; i < N_DETECTIONS; i++) {
        int pattern = i % TEST_PATTERN_COUNT;
        int f;
        for (f = 0; f < N_DELTA_FIELDS; f++)
            d->deltas[i * N_DELTA_FIELDS + f] =
                delta_patterns[pattern * N_DELTA_FIELDS + f];

#ifdef CHECK
        const int32_t *del = d->deltas  + i * N_DELTA_FIELDS;
        int32_t       *chk = d->check   + i * N_OUTPUT_FIELDS;

        int cell = i / ANCHOR_ROTATIONS;
        int row  = cell / ANCHOR_GRID_W;
        int col  = cell % ANCHOR_GRID_W;
        int k    = i % ANCHOR_ROTATIONS;
        int32_t cx = ANCHOR_CX_START + col * ANCHOR_STEP;
        int32_t cy = ANCHOR_CY_START + row * ANCHOR_STEP;
        int32_t yaw = k ? ANCHOR_YAW_1 : 0;

        chk[0] = (int32_t)(((int64_t)del[0] * ANCHOR_DIAG) >> FRAC_BITS) + cx;
        chk[1] = (int32_t)(((int64_t)del[1] * ANCHOR_DIAG) >> FRAC_BITS) + cy;
        chk[2] = (int32_t)(((int64_t)del[2] * ANCHOR_D0) >> FRAC_BITS)
               + ANCHOR_CZ;
        chk[3] = (int32_t)(((int64_t)(FIXED_ONE + del[3]) * ANCHOR_D0)
                           >> FRAC_BITS);
        chk[4] = (int32_t)(((int64_t)(FIXED_ONE + del[4]) * ANCHOR_D1)
                           >> FRAC_BITS);
        chk[5] = (int32_t)(((int64_t)(FIXED_ONE + del[5]) * ANCHOR_D2)
                           >> FRAC_BITS);
        chk[6] = del[6] + yaw;
#endif
    }

    for (i = 0; i < N_DETECTIONS; i++) {
        float psm = psm_patterns[i % TEST_PATTERN_COUNT];
        d->psm[i]        = psm;
#ifdef CHECK
        d->prob_check[i] = 1.0f / (1.0f + expf(-psm));
#endif
    }
}
