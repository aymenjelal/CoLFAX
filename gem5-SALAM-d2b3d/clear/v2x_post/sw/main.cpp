#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include "bench.h"
#include "../../../common/m5ops.h"
#include "../v2x_post_clstr_hw_defines.h"

delta_struct ds;

// DRAM base for input/output buffers
#define BASE  0x80c00000

#define DELTAS_OFFSET  0
#define ANCHORS_OFFSET (DELTAS_OFFSET  + N_DETECTIONS * N_DELTA_FIELDS  * sizeof(float))
#define OUTPUT_OFFSET  (ANCHORS_OFFSET + N_ANCHOR_FIELDS                * sizeof(float))
#define CHECK_OFFSET   (OUTPUT_OFFSET  + N_DETECTIONS * N_OUTPUT_FIELDS * sizeof(float))

// TOP PIO register layout (PIOSize=25):
//   TOP+0  : flags (uint8_t)
//   TOP+1  : deltas_addr  (8-byte PIO field; ARM writes 32-bit ptr to lower 4)
//   TOP+9  : anchors_addr
//   TOP+17 : output_addr
volatile uint8_t  * top         = (uint8_t  *)(TOP);
volatile uint32_t * DELTAS_ADDR = (uint32_t *)(TOP + 1);
volatile uint32_t * ANCHORS_ADDR= (uint32_t *)(TOP + 9);
volatile uint32_t * OUTPUT_ADDR = (uint32_t *)(TOP + 17);

int main(void) {
    float * deltas  = (float *)(BASE + DELTAS_OFFSET);
    float * anchors = (float *)(BASE + ANCHORS_OFFSET);
    float * output  = (float *)(BASE + OUTPUT_OFFSET);
    float * check   = (float *)(BASE + CHECK_OFFSET);

    float psm[N_DETECTIONS];
    float prob[N_DETECTIONS];
    float prob_check[N_DETECTIONS];

    stage = 0;
    volatile int count = 0;

    ds.deltas  = deltas;
    ds.anchors = anchors;
    ds.output  = output;
    ds.check   = check;
    ds.psm        = psm;
    ds.prob       = prob;
    ds.prob_check = prob_check;

    printf("Generating data\n");
    genData(&ds);   // fills deltas, anchors, psm, and computes check[]/prob_check[] via CPU reference
    printf("Data generated\n");

    // Write DRAM addresses into TOP's PIO argument registers
    *DELTAS_ADDR  = (uint32_t)(void *)deltas;
    *ANCHORS_ADDR = (uint32_t)(void *)anchors;
    *OUTPUT_ADDR  = (uint32_t)(void *)output;

    printf("Starting job\n");
    m5_reset_stats();
    *top = 0x01;   // non-blocking: kicks off delta_to_boxes3d and returns immediately

#ifdef SIGMOID_PARALLEL
    // CPU runs sigmoid on the classification logits while the accelerator
    // computes delta_to_boxes3d in hardware — independent work, done in parallel.
    for (int i = 0; i < N_DETECTIONS; i++)
        prob[i] = 1.0f / (1.0f + expf(-psm[i]));

    while (stage < 1) count++;
#else
    while (stage < 1) count++;

    // Sequential: sigmoid only starts after the accelerator has finished.
    for (int i = 0; i < N_DETECTIONS; i++)
        prob[i] = 1.0f / (1.0f + expf(-psm[i]));
#endif
    m5_dump_stats();
    printf("Job complete\n");

#ifdef CHECK
    bool fail = false;
    for (int i = 0; i < N_DETECTIONS; i++) {
        for (int f = 0; f < N_OUTPUT_FIELDS; f++) {
            float acc = output[i * N_OUTPUT_FIELDS + f];
            float ref = check [i * N_OUTPUT_FIELDS + f];
            float diff = fabsf(acc - ref);
            float tol  = fabsf(ref) * 1e-5f + 1e-6f;
            if (diff > tol) {
                fail = true;
                /* print raw IEEE-754 bits — avoids newlib %f malloc on bare-metal */
                uint32_t ai, ri;
                __builtin_memcpy(&ai, &acc, 4);
                __builtin_memcpy(&ri, &ref, 4);
                printf("Mismatch det=%d field=%d acc=0x%08x ref=0x%08x\n",
                       i, f, (unsigned)ai, (unsigned)ri);
            }
        }
    }

    for (int i = 0; i < N_DETECTIONS; i++) {
        float diff = fabsf(prob[i] - prob_check[i]);
        float tol  = fabsf(prob_check[i]) * 1e-5f + 1e-6f;
        if (diff > tol) {
            fail = true;
            uint32_t ai, ri;
            __builtin_memcpy(&ai, &prob[i], 4);
            __builtin_memcpy(&ri, &prob_check[i], 4);
            printf("Sigmoid mismatch det=%d acc=0x%08x ref=0x%08x\n",
                   i, (unsigned)ai, (unsigned)ri);
        }
    }

    if (fail)
        printf("Check Failed\n");
    else
        printf("Check Passed\n");
#endif

    m5_dump_stats();
    m5_exit();
}
