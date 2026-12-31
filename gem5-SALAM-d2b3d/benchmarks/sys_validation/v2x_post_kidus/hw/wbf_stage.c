#include "hw_defines.h"

/* Must match sw/wbf_peer.h's WBF_MAX_QUERY_BOXES / WBF_PEER_MAX_BOXES. */
#define WBF_MAX_QUERY_BOXES 256
#define WBF_PEER_MAX_BOXES  256

/*
 * wbf_stage -- one-time per-frame WBF box staging
 * ---------------------------------------------------
 * Mirrors iou_stage exactly (see its header): fired once per frame by the
 * CPU, before any wbf_top fires. DMAs every CAV's real WBF input boxes
 * (boxes_base_addr/counts_base_addr are the bases of main.cpp's
 * wbf_real_boxes/wbf_real_box_count, from gen_wbf_boxes.py) into
 * WBF_BOXES, one fixed WBF_PEER_MAX_BOXES-box-wide slot per CAV, 24
 * bytes/box (label,score,x1,y1,x2,y2 -- gen_wbf_boxes.py's blob layout).
 *
 * This models the real *memory-bandwidth* cost of moving this data with
 * real per-CAV byte counts, even though wbf_top/wbf_peer's compute side
 * still uses a synthetic comparison count (see main.cpp's
 * WBF_SYNTHETIC_NUM_LABELS placeholder) -- WBF_BOXES is staged but never
 * read back by the timing-only compute step, same convention iou_stage
 * already uses for IOU_ALL_BOXES.
 *
 * PIO layout (PIOSize=21):
 *   WBF_STAGE+0  : flags            (uint8_t)
 *   WBF_STAGE+1  : boxes_base_addr  (uint64_t slot, CPU writes low 32
 *                                    bits only -- see WbfStageBoxesAddr's
 *                                    comment in sw/wbf_peer.h)
 *   WBF_STAGE+9  : counts_base_addr (uint64_t slot, same convention)
 *   WBF_STAGE+17 : K                (uint32_t, CAV count this frame)
 */

void wbf_stage(uint64_t boxes_base_addr, uint64_t counts_base_addr,
               uint32_t K) {
    volatile uint8_t  * DmaWbfFlags   = (uint8_t  *)(DMA_WBF_Flags);
    volatile uint64_t * DmaWbfRdAddr  = (uint64_t *)(DMA_WBF_RdAddr);
    volatile uint64_t * DmaWbfWrAddr  = (uint64_t *)(DMA_WBF_WrAddr);
    volatile uint32_t * DmaWbfCopyLen = (uint32_t *)(DMA_WBF_CopyLen);

    volatile uint32_t * Counts = (uint32_t *)(WBF_COUNTS);

    /* Stage every CAV's box count in one small transfer. Each store below
     * is read back before DEV_INIT fires: independent PIO stores in the
     * LLVM dataflow graph have no ordering guarantee (matches iou_stage.c/
     * top.c's proven pattern). */
    *DmaWbfRdAddr  = counts_base_addr;
    while (*DmaWbfRdAddr  != counts_base_addr);
    *DmaWbfWrAddr  = WBF_COUNTS;
    while (*DmaWbfWrAddr  != (uint64_t)WBF_COUNTS);
    *DmaWbfCopyLen = K * 4;
    while (*DmaWbfCopyLen != K * 4);

    *DmaWbfFlags = DEV_INIT;
    while ((*DmaWbfFlags & DEV_INTR) != DEV_INTR);
    *DmaWbfFlags = 0x00;
    while ((*DmaWbfFlags & DEV_INTR) == DEV_INTR);

    #pragma nonunroll
    for (uint32_t c = 0; c < K; c++) {
        uint32_t count = Counts[c];
        if (count == 0)
            continue;

        uint64_t src = boxes_base_addr +
            (uint64_t)c * WBF_MAX_QUERY_BOXES * 24;
        uint64_t dst = WBF_BOXES +
            (uint64_t)c * WBF_PEER_MAX_BOXES * 24;
        uint32_t len = count * 24;

        *DmaWbfRdAddr  = src;
        while (*DmaWbfRdAddr  != src);
        *DmaWbfWrAddr  = dst;
        while (*DmaWbfWrAddr  != dst);
        *DmaWbfCopyLen = len;
        while (*DmaWbfCopyLen != len);

        *DmaWbfFlags = DEV_INIT;
        while ((*DmaWbfFlags & DEV_INTR) != DEV_INTR);
        *DmaWbfFlags = 0x00;
        while ((*DmaWbfFlags & DEV_INTR) == DEV_INTR);
    }
}
