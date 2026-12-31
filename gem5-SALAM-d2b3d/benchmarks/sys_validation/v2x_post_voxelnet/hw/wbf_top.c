#include "hw_defines.h"

#define DEV_INIT  0x01
#define DEV_INTR  0x04

/*
 * wbf_top -- WBF box-matching timing driver
 * -------------------------------------------------------------
 * Mirrors iou_top/iou_peer exactly (orchestrator kernel + reused
 * IouPeerUnit for timing): fired once per LABEL GROUP by the CPU, after
 * the real match/merge decision for every box in that group has already
 * been made in software (see sw/wbf_fusion.h's run_wbf_stage -- the real
 * intersection/union/IoU geometry needed to decide match-vs-append can't
 * be done by a timing-only accelerator, so the CPU does it for real and
 * only needs this fire to charge realistic hardware cycles for the total
 * comparison count that decision-making already performed).
 *
 * An earlier version fired wbf_top/wbf_peer once per BOX instead (194
 * fires for a 3-CAV/194-box frame, vs iou_top's 6 fires for the same
 * frame's CAV pairs) -- both paid nearly identical ~5us fixed overhead per
 * fire (PIO+interrupt round trip), so the WBF stage cost ~30x what IoU
 * peer-weight did despite doing LESS real comparison work overall. Same
 * anti-pattern iou_top.c's own header comment already documents fixing
 * once (per-query-box firing dominated by per-fire overhead, not real
 * compute time) -- fixed here the same way: aggregate to one fire per
 * logical unit of work (a label group, not a box).
 *
 * PIO layout (PIOSize=5):
 *   WBF_TOP+0 : flags           (uint8_t)
 *   WBF_TOP+1 : num_comparisons (uint32_t, this label group's total)
 */
void wbf_top(uint32_t num_comparisons) {
    volatile uint8_t  * WbfPeerFlags  = (uint8_t  *)(WBF_PEER);
    volatile uint32_t * WbfPeerConfig = (uint32_t *)(WBF_PEER + 1);
    volatile float    * WbfPeerBest   = (float    *)(WBF_PEER + 5);

    /* Read back before DEV_INIT: independent PIO stores in the LLVM
     * dataflow graph have no ordering guarantee (same hazard top.c/
     * iou_top.c guard against). */
    *WbfPeerConfig = num_comparisons;
    while (*WbfPeerConfig != num_comparisons);

    *WbfPeerFlags = DEV_INIT;
    while ((*WbfPeerFlags & DEV_INTR) != DEV_INTR);
    (void)*WbfPeerBest;   /* never a real value (timing-only); discarded */
    *WbfPeerFlags = 0x00;
    while ((*WbfPeerFlags & DEV_INTR) == DEV_INTR);
}
