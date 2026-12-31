#include "hw_defines.h"

/* Must match sw/nms_peer.h's NMS_MAX_QUERY_BOXES / NMS_PEER_MAX_BOXES. */
#define NMS_MAX_QUERY_BOXES 256
#define NMS_PEER_MAX_BOXES  256

/*
 * nms_stage -- one-time per-frame NMS box staging
 * ---------------------------------------------------
 * Mirrors wbf_stage exactly (see its header): fired once per frame by the
 * CPU, before the real NMS port runs. DMAs every CAV's real survivor boxes
 * (boxes_base_addr/counts_base_addr are the bases of main.cpp's
 * wbf_real_boxes/wbf_real_box_count -- reused as-is, since the real
 * reference's post_process() feeds the identical pooled box2d/score list
 * into both the wbf and NMS branches before branching on
 * post_processor_type) into NMS_BOXES, one fixed NMS_PEER_MAX_BOXES-box-
 * wide slot per CAV, 24 bytes/box (label,score,x1,y1,x2,y2 -- same blob
 * layout as WBF_BOXES; NMS just never reads the label field back).
 *
 * This models the real *memory-bandwidth* cost of moving this data with
 * real per-CAV byte counts. NMS_BOXES is staged but never read back by
 * the compute side (sw/nms_peer.h's real CPU-side NMS port reads the same
 * data directly from DRAM instead, exactly like wbf_top/wbf_peer never
 * reading WBF_BOXES back) -- same convention iou_stage/wbf_stage already
 * use.
 *
 * PIO layout (PIOSize=21):
 *   NMS_STAGE+0  : flags            (uint8_t)
 *   NMS_STAGE+1  : boxes_base_addr  (uint64_t slot, CPU writes low 32
 *                                    bits only -- see NmsStageBoxesAddr's
 *                                    comment in sw/nms_peer.h)
 *   NMS_STAGE+9  : counts_base_addr (uint64_t slot, same convention)
 *   NMS_STAGE+17 : K                (uint32_t, CAV count this frame)
 */

void nms_stage(uint64_t boxes_base_addr, uint64_t counts_base_addr,
               uint32_t K) {
    volatile uint8_t  * DmaNmsFlags   = (uint8_t  *)(DMA_NMS_Flags);
    volatile uint64_t * DmaNmsRdAddr  = (uint64_t *)(DMA_NMS_RdAddr);
    volatile uint64_t * DmaNmsWrAddr  = (uint64_t *)(DMA_NMS_WrAddr);
    volatile uint32_t * DmaNmsCopyLen = (uint32_t *)(DMA_NMS_CopyLen);

    volatile uint32_t * Counts = (uint32_t *)(NMS_COUNTS);

    /* Stage every CAV's box count in one small transfer. Each store below
     * is read back before DEV_INIT fires: independent PIO stores in the
     * LLVM dataflow graph have no ordering guarantee (matches iou_stage.c/
     * wbf_stage.c/top.c's proven pattern). */
    *DmaNmsRdAddr  = counts_base_addr;
    while (*DmaNmsRdAddr  != counts_base_addr);
    *DmaNmsWrAddr  = NMS_COUNTS;
    while (*DmaNmsWrAddr  != (uint64_t)NMS_COUNTS);
    *DmaNmsCopyLen = K * 4;
    while (*DmaNmsCopyLen != K * 4);

    *DmaNmsFlags = DEV_INIT;
    while ((*DmaNmsFlags & DEV_INTR) != DEV_INTR);
    *DmaNmsFlags = 0x00;
    while ((*DmaNmsFlags & DEV_INTR) == DEV_INTR);

    #pragma nonunroll
    for (uint32_t c = 0; c < K; c++) {
        uint32_t count = Counts[c];
        if (count == 0)
            continue;

        uint64_t src = boxes_base_addr +
            (uint64_t)c * NMS_MAX_QUERY_BOXES * 24;
        uint64_t dst = NMS_BOXES +
            (uint64_t)c * NMS_PEER_MAX_BOXES * 24;
        uint32_t len = count * 24;

        *DmaNmsRdAddr  = src;
        while (*DmaNmsRdAddr  != src);
        *DmaNmsWrAddr  = dst;
        while (*DmaNmsWrAddr  != dst);
        *DmaNmsCopyLen = len;
        while (*DmaNmsCopyLen != len);

        *DmaNmsFlags = DEV_INIT;
        while ((*DmaNmsFlags & DEV_INTR) != DEV_INTR);
        *DmaNmsFlags = 0x00;
        while ((*DmaNmsFlags & DEV_INTR) == DEV_INTR);
    }
}
