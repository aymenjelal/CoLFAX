#include "hw_defines.h"

/* Per-box byte sizes. Anchors are generated inside delta_to_boxes3d. */
#define DELTA_BYTES      ((uint32_t)(N_DELTA_FIELDS  * sizeof(int32_t)))
#define OUTPUT_BYTES     ((uint32_t)(N_OUTPUT_FIELDS * sizeof(int32_t)))
#define CONFIG_COUNT_SHIFT 1
#define CONFIG_INDEX_SHIFT 13

/*
 * top — double-buffer orchestration controller
 * ---------------------------------------------
 * DMA the first CHUNK_SIZE-sized window into DELTAS_A before the loop.
 * Each loop iteration fires the delta kernel on the current bank (A or B,
 * tracked by `which`), prefetches the *next* chunk into the other DELTAS
 * bank via dma_in, and drains the *previous* chunk's results from the
 * other OUTPUT bank via dma_out -- kernel and both DMA engines overlap.
 * The last chunk's output is drained in an epilogue after the loop.
 *
 * Latency strategy: hide DMA behind compute via double buffering, and keep
 * PIO off the critical path. The kernel is fired FIRST each iteration so
 * the descriptor programming of both DMA engines (~100ns per register
 * access) happens inside the kernel's fixed-latency window instead of
 * delaying it; the kernel only touches bank `which` while both DMAs touch
 * the opposite banks, so the reorder is hazard-free. Loop-invariant
 * CopyLen values are programmed once outside the loop. Each remaining
 * descriptor write is still read back before DEV_INIT is fired: these are
 * independent PIO stores in the LLVM dataflow graph with no ordering
 * guarantee, so without the read-back DEV_INIT could reach the DMA
 * controller before an address write lands.
 *
 * PIO layout (PIOSize=25):
 *   TOP+0  : flags (uint8_t)
 *   TOP+1  : deltas_addr  (uint64_t DRAM pointer)
 *   TOP+9  : anchors_addr (uint64_t DRAM pointer)
 *   TOP+17 : output_addr  (uint64_t DRAM pointer)
 */

void top(uint64_t deltas_addr, uint64_t anchors_addr, uint64_t output_addr) {
    volatile uint8_t  * DeltaFlags  = (uint8_t  *)(DELTA_TO_BOXES3D);
    volatile uint32_t * DeltaConfig = (uint32_t *)(DELTA_TO_BOXES3D + 1);
    volatile uint8_t  * DmaInFlags    = (uint8_t  *)(DMA_IN_Flags);
    volatile uint64_t * DmaInRdAddr   = (uint64_t *)(DMA_IN_RdAddr);
    volatile uint64_t * DmaInWrAddr   = (uint64_t *)(DMA_IN_WrAddr);
    volatile uint32_t * DmaInCopyLen  = (uint32_t *)(DMA_IN_CopyLen);
    volatile uint8_t  * DmaOutFlags   = (uint8_t  *)(DMA_OUT_Flags);
    volatile uint64_t * DmaOutRdAddr   = (uint64_t *)(DMA_OUT_RdAddr);
    volatile uint64_t * DmaOutWrAddr   = (uint64_t *)(DMA_OUT_WrAddr);
    volatile uint32_t * DmaOutCopyLen  = (uint32_t *)(DMA_OUT_CopyLen);
    uint32_t chunk_start;

    /* Retained for compatibility with the existing TOP PIO layout. */
    (void)anchors_addr;

    uint32_t which = 0;

    uint32_t first_cout = N_DETECTIONS; 

    if (first_cout > CHUNK_SIZE)
        first_cout = CHUNK_SIZE;

    uint64_t first_src = deltas_addr;
    uint64_t first_dst = DELTAS_A; 
    uint32_t first_len = first_cout * DELTA_BYTES;

    *DmaInRdAddr  = first_src;
    *DmaInWrAddr = first_dst; 
    *DmaInCopyLen = first_len; 

    //Do we need this?? 
    while (*DmaInRdAddr  != first_src);
    while (*DmaInWrAddr  != first_dst);
    while (*DmaInCopyLen != first_len);

    *DmaInFlags   = DEV_INIT;
    while ((*DmaInFlags & DEV_INTR) != DEV_INTR);

    //Do we need this?? 
    *DmaInFlags = 0x00;
    while ((*DmaInFlags & DEV_INTR) == DEV_INTR);

    //Do we need this
    *DeltaFlags = 0x00;
    while ((*DeltaFlags & DEV_INTR) == DEV_INTR);

#ifndef SKIP_OUTPUT_DMA
    /* In-loop output drains always move a full chunk (only the final chunk
     * can be partial, and the epilogue handles that one), so program the
     * length once here instead of every iteration. */
    *DmaOutCopyLen = CHUNK_SIZE * OUTPUT_BYTES;
    while (*DmaOutCopyLen != CHUNK_SIZE * OUTPUT_BYTES);
#endif

    /* DmaInCopyLen still holds first_len from the preload; track the
     * programmed value so the loop only rewrites the register when a
     * prefetch length actually differs (at most once, for a partial
     * final chunk). */
    uint32_t in_len_prog = first_len;

    #pragma nonunroll
    for (chunk_start = 0; chunk_start < N_DETECTIONS; chunk_start += CHUNK_SIZE) {
        uint32_t count = N_DETECTIONS - chunk_start;

        if (count > CHUNK_SIZE)
            count = CHUNK_SIZE;
        
        uint32_t has_previous = chunk_start > 0;
        uint32_t next_start = chunk_start + CHUNK_SIZE;
        uint32_t has_next = next_start < N_DETECTIONS;

        /* Fire the kernel on the current bank FIRST: the DMA descriptor
         * programming below then executes inside the kernel's fixed-latency
         * window instead of delaying it. The kernel only touches bank
         * `which`; both DMAs touch the opposite banks, so no hazard. */
        uint32_t packed_config =
            (chunk_start << CONFIG_INDEX_SHIFT)
            | (count << CONFIG_COUNT_SHIFT)
            | which;

        *DeltaConfig = packed_config;
        while (*DeltaConfig != packed_config);

        *DeltaFlags = DEV_INIT;

        /* Prefetch the next chunk into the other DELTAS bank. */
        if (has_next) {
            uint32_t next_count = N_DETECTIONS - next_start;
            if (next_count > CHUNK_SIZE)
                next_count = CHUNK_SIZE;

            uint64_t src = deltas_addr + (uint64_t)next_start * DELTA_BYTES;
            uint64_t dst = which ? DELTAS_A : DELTAS_B;
            uint32_t len = next_count * DELTA_BYTES;

            *DmaInRdAddr  = src;
            *DmaInWrAddr  = dst;

            while (*DmaInRdAddr  != src);
            while (*DmaInWrAddr  != dst);

            if (len != in_len_prog) {
                *DmaInCopyLen = len;
                while (*DmaInCopyLen != len);
                in_len_prog = len;
            }

            *DmaInFlags = DEV_INIT;
        }

#ifndef SKIP_OUTPUT_DMA
        /* Drain the previous chunk's results from the other OUTPUT bank.
         * That chunk is never the last one, so its length is always the
         * full-chunk value programmed before the loop. */
        if (has_previous) {
            uint32_t previous_start = chunk_start - CHUNK_SIZE;

            uint64_t src = which ? OUTPUT_A : OUTPUT_B;

            uint64_t dst =
                output_addr +
                (uint64_t)previous_start * OUTPUT_BYTES;

            *DmaOutRdAddr = src;
            *DmaOutWrAddr = dst;

            while (*DmaOutRdAddr != src);
            while (*DmaOutWrAddr != dst);

            *DmaOutFlags = DEV_INIT;
        }
#endif

        /* Kernel, prefetch, and drain are all in flight here. */
        while ((*DeltaFlags & DEV_INTR) != DEV_INTR);
        *DeltaFlags = 0x00;
        while ((*DeltaFlags & DEV_INTR) == DEV_INTR);

        if (has_next) {
            while ((*DmaInFlags & DEV_INTR) != DEV_INTR);
            *DmaInFlags = 0;
            while ((*DmaInFlags & DEV_INTR) == DEV_INTR);
        }

#ifndef SKIP_OUTPUT_DMA
        if (has_previous) {
            while ((*DmaOutFlags & DEV_INTR) != DEV_INTR);
            *DmaOutFlags = 0;
            while ((*DmaOutFlags & DEV_INTR) == DEV_INTR);
        }
#endif

        if (has_next)
            which ^= 1;
    }

#ifndef SKIP_OUTPUT_DMA
    /* The final result has no following iteration in which to drain it. */
    uint32_t final_start =
        ((N_DETECTIONS - 1) / CHUNK_SIZE) * CHUNK_SIZE;
    uint32_t final_count = N_DETECTIONS - final_start;
    uint64_t final_src = which ? OUTPUT_B : OUTPUT_A;
    uint64_t final_dst =
        output_addr + (uint64_t)final_start * OUTPUT_BYTES;
    uint32_t final_len = final_count * OUTPUT_BYTES;

    *DmaOutRdAddr = final_src;
    *DmaOutWrAddr = final_dst;

    while (*DmaOutRdAddr != final_src);
    while (*DmaOutWrAddr != final_dst);

    /* Register still holds the full-chunk length programmed before the
     * loop; rewrite only if the final chunk is partial. */
    if (final_len != CHUNK_SIZE * OUTPUT_BYTES) {
        *DmaOutCopyLen = final_len;
        while (*DmaOutCopyLen != final_len);
    }

    *DmaOutFlags = DEV_INIT;
    while ((*DmaOutFlags & DEV_INTR) != DEV_INTR);

    *DmaOutFlags = 0;
    while ((*DmaOutFlags & DEV_INTR) == DEV_INTR);
#endif
}
