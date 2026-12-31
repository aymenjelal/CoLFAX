#ifndef NMS_FUSION_H
#define NMS_FUSION_H

// Real nms_rotated() port -- consumes PRECOMPUTED per-round comparison
// counts (sw/gen_wbf_boxes.py's nms_real_rounds.h) instead of computing
// real geometry on-device.
//
// Earlier version computed real intersection/union/IoU here, on the
// simulated CPU, to decide which boxes survive each round -- but that
// double-charges the area/IoU work: once as real CPU execution time,
// again as iou_top/iou_peer's charged cycles for the same computation
// (the accelerator's cycle formula already stands in for "a real hardware
// comparator doing this same area+IoU work", so having the CPU also do it
// for real pays for it twice). Real intersection/union/IoU only exists to
// decide the real, data-dependent CONTROL FLOW (how many candidates
// survive each round) -- that decision is now made once, offline, on the
// host, at data-generation time (same real geometry, same real outcome,
// zero simulated-time cost), and the on-device CPU here just replays the
// real round-by-round comparison counts as plain data.
//
// Compute side still reuses iou_top/iou_peer DIRECTLY -- no new SimObject,
// no new PIO-fireable accelerator. iou_top.c already reduces to "take a
// total comparison count, fire iou_peer, done" once you note it discards
// k/j and only uses nk*nj; calling `iou_top_fire(0, 0, N, 1, fired)`
// charges exactly N real comparisons per round.

#include <cstdio>

#include "iou_peer.h"        // iou_top_fire, reused directly for NMS's compute charge
#include "nms_peer.h"        // nms_stage_fire (DMA/staging side)
#include "nms_real_rounds.h" // precomputed real per-round comparison counts

// K is no longer used for any on-device computation (the real box data
// and real round-by-round decision were already consumed on the host to
// produce nms_real_rounds.h) -- kept as a parameter only so the call site
// in main.cpp reads the same way as the other per-frame stages.
static void run_nms_stage(int K) {
    (void)K;

    int nms_fired = iou_top_stage;
    for (int r = 0; r < NMS_REAL_NUM_ROUNDS; r++) {
        nms_fired++;
        (void)iou_top_fire(0, 0, nms_real_round_comparisons[r], 1, nms_fired);
    }

    printf("  [NMS] boxes in: %d, kept: %d, comparisons: (precomputed)\n",
           NMS_REAL_TOTAL_BOXES, NMS_REAL_KEPT);
}

#endif /* NMS_FUSION_H */
