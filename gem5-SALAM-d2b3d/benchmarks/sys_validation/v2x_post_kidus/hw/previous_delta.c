#include "hw_defines.h"

void delta_to_boxes3d(uint32_t config) {
    uint32_t which = config & 1;
    uint32_t count = (config >> 1) & 0xff;
    uint32_t start = config >> 9;

    volatile int32_t *d = (int32_t *)(which ? DELTAS_B : DELTAS_A);
    volatile int32_t *o = (int32_t *)OUTPUT + start * N_OUTPUT_FIELDS;

    uint32_t cell = start / ANCHOR_ROTATIONS;
    uint32_t row  = cell / ANCHOR_GRID_W;
    uint32_t col  = cell % ANCHOR_GRID_W;
    uint32_t k    = start % ANCHOR_ROTATIONS;
    int32_t cx = ANCHOR_CX_START + (int32_t)col * ANCHOR_STEP;
    int32_t cy = ANCHOR_CY_START + (int32_t)row * ANCHOR_STEP;

    uint32_t i = 0;

    /*
     * x4 unrolled main loop.
     *
     * Each iteration covers 2 cells × 2 rotations.  Within a group the
     * anchor recurrence is resolved up-front so the 28 loads and the
     * compute for all four boxes carry no loop-carried dependencies and
     * can be issued in parallel by the scheduler.
     *
     * Requires k == 0 at the chunk boundary (guaranteed when CHUNK_SIZE
     * is a multiple of ANCHOR_ROTATIONS=2 and start is aligned).
     *
     * Loop II = 2 cycles per 4 boxes = 0.5 cycles/box (counter recurrence).
     */
    #pragma nounroll
    for (; i + 3 < count; i += 4) {

        /* ---- load all 28 fields: independent, issue in parallel ---- */
        int32_t dx0  = d[0],  dy0  = d[1],  dz0  = d[2],
                dd00 = d[3],  dd10 = d[4],  dd20 = d[5],  dyaw0 = d[6];
        int32_t dx1  = d[7],  dy1  = d[8],  dz1  = d[9],
                dd01 = d[10], dd11 = d[11], dd21 = d[12], dyaw1 = d[13];
        int32_t dx2  = d[14], dy2  = d[15], dz2  = d[16],
                dd02 = d[17], dd12 = d[18], dd22 = d[19], dyaw2 = d[20];
        int32_t dx3  = d[21], dy3  = d[22], dz3  = d[23],
                dd03 = d[24], dd13 = d[25], dd23 = d[26], dyaw3 = d[27];

        /* ---- resolve anchor for second cell pair ---- */
        col++;
        int32_t cx2 = cx + ANCHOR_STEP;
        int32_t cy2 = cy;
        if (col == ANCHOR_GRID_W) {
            col = 0; row++; cx2 = ANCHOR_CX_START; cy2 = cy + ANCHOR_STEP;
        }

       /* ---- boxes 0-1: both rotations of first cell ---- */
        o[0]  = (int32_t)(((int64_t)dx0  * ANCHOR_DIAG) >> FRAC_BITS) + cx;
        o[1]  = (int32_t)(((int64_t)dy0  * ANCHOR_DIAG) >> FRAC_BITS) + cy;
        o[2]  = (int32_t)(((int64_t)dz0  * ANCHOR_D0)   >> FRAC_BITS) + ANCHOR_CZ;
        o[3]  = (int32_t)(((int64_t)(FIXED_ONE + dd00)  * ANCHOR_D0)  >> FRAC_BITS);
        o[4]  = (int32_t)(((int64_t)(FIXED_ONE + dd10)  * ANCHOR_D1)  >> FRAC_BITS);
        o[5]  = (int32_t)(((int64_t)(FIXED_ONE + dd20)  * ANCHOR_D2)  >> FRAC_BITS);
        o[6]  = dyaw0;

        o[7]  = (int32_t)(((int64_t)dx1  * ANCHOR_DIAG) >> FRAC_BITS) + cx;
        o[8]  = (int32_t)(((int64_t)dy1  * ANCHOR_DIAG) >> FRAC_BITS) + cy;
        o[9]  = (int32_t)(((int64_t)dz1  * ANCHOR_D0)   >> FRAC_BITS) + ANCHOR_CZ;
        o[10] = (int32_t)(((int64_t)(FIXED_ONE + dd01)  * ANCHOR_D0)  >> FRAC_BITS);
        o[11] = (int32_t)(((int64_t)(FIXED_ONE + dd11)  * ANCHOR_D1)  >> FRAC_BITS);
        o[12] = (int32_t)(((int64_t)(FIXED_ONE + dd21)  * ANCHOR_D2)  >> FRAC_BITS);
        o[13] = dyaw1 + ANCHOR_YAW_1;

        /* ---- boxes 2-3: both rotations of second cell ---- */
        o[14] = (int32_t)(((int64_t)dx2  * ANCHOR_DIAG) >> FRAC_BITS) + cx2;
        o[15] = (int32_t)(((int64_t)dy2  * ANCHOR_DIAG) >> FRAC_BITS) + cy2;
        o[16] = (int32_t)(((int64_t)dz2  * ANCHOR_D0)   >> FRAC_BITS) + ANCHOR_CZ;
        o[17] = (int32_t)(((int64_t)(FIXED_ONE + dd02)  * ANCHOR_D0)  >> FRAC_BITS);
        o[18] = (int32_t)(((int64_t)(FIXED_ONE + dd12)  * ANCHOR_D1)  >> FRAC_BITS);
        o[19] = (int32_t)(((int64_t)(FIXED_ONE + dd22)  * ANCHOR_D2)  >> FRAC_BITS);
        o[20] = dyaw2;

        o[21] = (int32_t)(((int64_t)dx3  * ANCHOR_DIAG) >> FRAC_BITS) + cx2;
        o[22] = (int32_t)(((int64_t)dy3  * ANCHOR_DIAG) >> FRAC_BITS) + cy2;
        o[23] = (int32_t)(((int64_t)dz3  * ANCHOR_D0)   >> FRAC_BITS) + ANCHOR_CZ;
        o[24] = (int32_t)(((int64_t)(FIXED_ONE + dd03)  * ANCHOR_D0)  >> FRAC_BITS);
        o[25] = (int32_t)(((int64_t)(FIXED_ONE + dd13)  * ANCHOR_D1)  >> FRAC_BITS);
        o[26] = (int32_t)(((int64_t)(FIXED_ONE + dd23)  * ANCHOR_D2)  >> FRAC_BITS);
        o[27] = dyaw3 + ANCHOR_YAW_1;

        /* ---- advance anchor past this group's second cell ---- */
        col++;
        cx = cx2 + ANCHOR_STEP;
        cy = cy2;
        if (col == ANCHOR_GRID_W) {
            col = 0; row++; cx = ANCHOR_CX_START; cy = cy2 + ANCHOR_STEP;
        }

        d += 4 * N_DELTA_FIELDS;
        o += 4 * N_OUTPUT_FIELDS;
    }

    /* Scalar tail: handles count not divisible by 4. */
    #pragma nounroll
    for (; i < count; i++) {
        int32_t dx   = d[0];
        int32_t dy   = d[1];
        int32_t dz   = d[2];
        int32_t dd0  = d[3];
        int32_t dd1  = d[4];
        int32_t dd2  = d[5];
        int32_t dyaw = d[6];

        int32_t yaw = k ? ANCHOR_YAW_1 : 0;

        o[0] = (int32_t)(((int64_t)dx * ANCHOR_DIAG) >> FRAC_BITS) + cx;
        o[1] = (int32_t)(((int64_t)dy * ANCHOR_DIAG) >> FRAC_BITS) + cy;
        o[2] = (int32_t)(((int64_t)dz * ANCHOR_D0) >> FRAC_BITS) + ANCHOR_CZ;
        o[3] = (int32_t)(((int64_t)(FIXED_ONE + dd0) * ANCHOR_D0) >> FRAC_BITS);
        o[4] = (int32_t)(((int64_t)(FIXED_ONE + dd1) * ANCHOR_D1) >> FRAC_BITS);
        o[5] = (int32_t)(((int64_t)(FIXED_ONE + dd2) * ANCHOR_D2) >> FRAC_BITS);
        o[6] = dyaw + yaw;

        d += N_DELTA_FIELDS;
        o += N_OUTPUT_FIELDS;

        k ^= 1;
        if (k == 0) {
            col++;
            cx += ANCHOR_STEP;
            if (col == ANCHOR_GRID_W) {
                col = 0;
                row++;
                cx = ANCHOR_CX_START;
                cy += ANCHOR_STEP;
            }
        }
    }
}
