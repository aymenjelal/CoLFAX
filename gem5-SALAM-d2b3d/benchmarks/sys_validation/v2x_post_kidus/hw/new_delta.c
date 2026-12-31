#include "hw_defines.h"

/*
 * delta_to_boxes3d — 1 box/cycle sustained throughput.
 *
 * SALAM pipelines loop iterations automatically (scheduling window =
 * sched_threshold, default 10000), so no manual stage registers are
 * needed. The throughput limits are:
 *
 *   1. uidActive: each static instruction is a non-pipelined FU busy
 *      for runtime_cycles. A 2-cycle mul accepts one input per 2 cycles.
 *   2. The loop recurrence: counter add -> icmp -> br.
 *
 * The loop recurrence is add(1) -> icmp(1) -> br(1) = 3 cycles per
 * iteration. Unrolling by 4 yields 4 boxes per 3-cycle iteration
 * (0.75 cycles/box sustained). The duplicated static multiplies model
 * the throughput of one 2-stage pipelined multiplier per lane in RTL.
 *
 * Port requirements per iteration (set in config.yml):
 *   DELTAS 28 loads, ANCHORS 32 loads, OUTPUT 28 stores.
 *
 * Assumes N is a multiple of 4 (N_DETECTIONS = 4; 35200 = 4*8800).
 */

static inline __attribute__((always_inline))
void one_box(volatile int32_t *del, volatile int32_t *anc,
             volatile int32_t *out, uint32_t delta_index, uint32_t anchor_index)
{
    uint32_t d = delta_index;
    uint32_t a = anchor_index;
    uint32_t o = delta_index;

    int32_t diag = anc[a + 7];
    int32_t d0   = anc[a + 3];

    out[o + 0] = (int32_t)(((int64_t)del[d + 0] * diag) >> FRAC_BITS) + anc[a + 0];
    out[o + 1] = (int32_t)(((int64_t)del[d + 1] * diag) >> FRAC_BITS) + anc[a + 1];
    out[o + 2] = (int32_t)(((int64_t)del[d + 2] * d0)   >> FRAC_BITS) + anc[a + 2];
    out[o + 3] = (int32_t)(((int64_t)(FIXED_ONE + del[d + 3]) * d0)         >> FRAC_BITS);
    out[o + 4] = (int32_t)(((int64_t)(FIXED_ONE + del[d + 4]) * anc[a + 4]) >> FRAC_BITS);
    out[o + 5] = (int32_t)(((int64_t)(FIXED_ONE + del[d + 5]) * anc[a + 5]) >> FRAC_BITS);
    out[o + 6] = del[d + 6] + anc[a + 6];
}

void delta_to_boxes3d(uint32_t N) {
    volatile int32_t *del = (int32_t *)DELTAS;
    volatile int32_t *anc = (int32_t *)ANCHORS;
    volatile int32_t *out = (int32_t *)OUTPUT;

    uint32_t delta_index = 0;
    uint32_t anchor_index = 0;
    #pragma nounroll
    for (uint32_t i = 0; i < N; i += 4) {
        one_box(del, anc, out, delta_index,      anchor_index);
        one_box(del, anc, out, delta_index + 7,  anchor_index + 8);
        one_box(del, anc, out, delta_index + 14, anchor_index + 16);
        one_box(del, anc, out, delta_index + 21, anchor_index + 24);

        delta_index  += 28;
        anchor_index += 32;
    }
}
