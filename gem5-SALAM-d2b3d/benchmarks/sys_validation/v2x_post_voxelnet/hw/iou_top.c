#include "hw_defines.h"

/*
 * iou_top -- per-(k,j)-pair IoU timing driver
 * ---------------------------------------------
 * Fired once per (k,j) CAV pair by the CPU, after iou_stage has staged
 * every CAV's boxes into IOU_ALL_BOXES for the frame (see iou_stage.c,
 * kept for realistic DMA memory-traffic modeling even though this
 * kernel no longer reads back from it -- see below).
 *
 * Fires iou_peer exactly ONCE per pair, not once per query box: an
 * earlier version looped bi in [0,nk) and fired iou_peer per query box,
 * which meant 33,120 individual PIO handshakes for a 16-CAV/~138-box
 * workload (240 pairs * ~138 boxes) -- each handshake's fixed overhead
 * dominated the total runtime (~31.6ms) even though iou_peer's own
 * compute-only time was ~1.5ms, nowhere close to a real IoU comparator's
 * per-pair cost. iou_peer (IouPeerUnit) already models the WHOLE nk*nj
 * comparison matrix for a pair in one fire (cycles = pipeline_stages +
 * ceil(nk*nj/boxes_per_cycle)), so firing it once per pair here is both
 * correct and ~2 orders of magnitude cheaper in fire-handshake overhead.
 *
 * PIO layout (PIOSize=21):
 *   IOU_TOP+0  : flags        (uint8_t)
 *   IOU_TOP+1  : k            (uint32_t, query CAV index)
 *   IOU_TOP+5  : j            (uint32_t, comparison CAV index)
 *   IOU_TOP+9  : nk           (uint32_t, query box count)
 *   IOU_TOP+13 : nj           (uint32_t, comparison box count)
 *   IOU_TOP+17 : pair_sum_out (float32, written by iou_top)
 */

void iou_top(uint32_t k, uint32_t j, uint32_t nk, uint32_t nj) {
    volatile uint8_t  * IouPeerFlags  = (uint8_t  *)(IOU_PEER);
    volatile uint32_t * IouPeerConfig = (uint32_t *)(IOU_PEER + 1);
    volatile float    * IouPeerBest   = (float    *)(IOU_PEER + 5);

    volatile float * SumOut = (float *)(IOU_TOP + 17);

    /* k/j only identify which CAVs this pair covers; iou_peer's timing
     * formula only needs nk*nj (see header comment above). */
    (void)k;
    (void)j;

    uint32_t total_comparisons = nk * nj;

    /* Read back before DEV_INIT: independent PIO stores in the LLVM
     * dataflow graph have no ordering guarantee (same hazard top.c
     * documents), and without this the first fire launched with the
     * config register still 0 -- observed as a spurious 17-cycle
     * num_comparisons=0 fire and the last pair going unaccounted. */
    *IouPeerConfig = total_comparisons;
    while (*IouPeerConfig != total_comparisons);

    *IouPeerFlags = DEV_INIT;
    while ((*IouPeerFlags & DEV_INTR) != DEV_INTR);

    float best = *IouPeerBest;

    *IouPeerFlags = 0x00;
    while ((*IouPeerFlags & DEV_INTR) == DEV_INTR);

    *SumOut = best;
}
