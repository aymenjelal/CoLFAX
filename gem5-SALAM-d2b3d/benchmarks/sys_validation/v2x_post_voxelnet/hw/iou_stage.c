#include "hw_defines.h"

/* Must match sw/iou_peer.h's IOU_MAX_QUERY_BOXES / IOU_PEER_MAX_BOXES. */
#define IOU_MAX_QUERY_BOXES 200
#define IOU_PEER_MAX_BOXES  256

/*
 * iou_stage -- one-time per-frame box staging
 * ---------------------------------------------
 * Fired once per frame by the CPU, before any iou_top pair fires. DMAs
 * every CAV's box array (boxes_base_addr/counts_base_addr are the bases
 * of main.cpp's g_cav_boxes/g_cav_box_count) into IOU_ALL_BOXES, one
 * fixed IOU_PEER_MAX_BOXES-box-wide slot per CAV.
 *
 * This replaces the earlier per-(k,j)-pair re-fetch design: with K CAVs
 * there are only K distinct box arrays but K*(K-1) pairs, so re-DMAing
 * per pair re-read the same ~K small DRAM addresses hundreds of times in
 * tight, fully-serialized succession -- which triggered a gem5 snoop
 * filter panic ("SF value ... missing the original request" in
 * updateSnoopResponse), never hit by top.c's dma_in/dma_out because those
 * stream a large array linearly, each address touched exactly once.
 * Staging once per frame cuts DMA transfers from K*(K-1)*2 to K+1 and
 * avoids the repeated-same-address pattern entirely.
 *
 * PIO layout (PIOSize=21):
 *   IOU_STAGE+0  : flags            (uint8_t)
 *   IOU_STAGE+1  : boxes_base_addr  (uint64_t slot, CPU writes low 32
 *                                    bits only -- see IouStageBoxesAddr's
 *                                    comment in sw/iou_peer.h)
 *   IOU_STAGE+9  : counts_base_addr (uint64_t slot, same convention)
 *   IOU_STAGE+17 : K                (uint32_t, CAV count this frame)
 */

void iou_stage(uint64_t boxes_base_addr, uint64_t counts_base_addr,
               uint32_t K) {
    volatile uint8_t  * DmaIouFlags   = (uint8_t  *)(DMA_IOU_Flags);
    volatile uint64_t * DmaIouRdAddr  = (uint64_t *)(DMA_IOU_RdAddr);
    volatile uint64_t * DmaIouWrAddr  = (uint64_t *)(DMA_IOU_WrAddr);
    volatile uint32_t * DmaIouCopyLen = (uint32_t *)(DMA_IOU_CopyLen);

    volatile uint32_t * Counts = (uint32_t *)(IOU_COUNTS);

    /* Stage every CAV's survivor count in one small transfer. Each store
     * below is read back before DEV_INIT fires: these are independent PIO
     * stores in the LLVM dataflow graph with no ordering guarantee, so
     * without the read-back DEV_INIT could reach dma_iou before a
     * descriptor write lands (matches top.c's proven pattern). */
    *DmaIouRdAddr  = counts_base_addr;
    while (*DmaIouRdAddr  != counts_base_addr);
    *DmaIouWrAddr  = IOU_COUNTS;
    while (*DmaIouWrAddr  != (uint64_t)IOU_COUNTS);
    *DmaIouCopyLen = K * 4;
    while (*DmaIouCopyLen != K * 4);

    *DmaIouFlags = DEV_INIT;
    while ((*DmaIouFlags & DEV_INTR) != DEV_INTR);
    *DmaIouFlags = 0x00;
    while ((*DmaIouFlags & DEV_INTR) == DEV_INTR);

    #pragma nonunroll
    for (uint32_t c = 0; c < K; c++) {
        uint32_t count = Counts[c];
        if (count == 0)
            continue;

        uint64_t src = boxes_base_addr +
            (uint64_t)c * IOU_MAX_QUERY_BOXES * 16;
        uint64_t dst = IOU_ALL_BOXES +
            (uint64_t)c * IOU_PEER_MAX_BOXES * 16;
        uint32_t len = count * 16;

        *DmaIouRdAddr  = src;
        while (*DmaIouRdAddr  != src);
        *DmaIouWrAddr  = dst;
        while (*DmaIouWrAddr  != dst);
        *DmaIouCopyLen = len;
        while (*DmaIouCopyLen != len);

        *DmaIouFlags = DEV_INIT;
        while ((*DmaIouFlags & DEV_INTR) != DEV_INTR);
        *DmaIouFlags = 0x00;
        while ((*DmaIouFlags & DEV_INTR) == DEV_INTR);
    }
}
