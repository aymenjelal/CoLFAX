#include "hw_defines.h"

/* Per-box byte sizes. Anchors are generated inside delta_to_boxes3d. */
#define DELTA_BYTES      ((uint32_t)(N_DELTA_FIELDS  * sizeof(int32_t)))
#define OUTPUT_BYTES     ((uint32_t)(N_OUTPUT_FIELDS * sizeof(int32_t)))

#define CONFIG_COUNT_SHIFT 1
#define CONFIG_INDEX_SHIFT 9

/*
 * top — double-buffer orchestration controller
 * ---------------------------------------------
 * Processes detections in chunks using two DELTAS banks. While the kernel runs
 * on one chunk, DMA loads the next chunk into the other bank. Anchors are
 * generated from grid counters, and all results accumulate in one OUTPUT bank.
 *
 * Pipeline per detection i:
 *   start kernel(chunk_start, count, A/B)
 *   DMA next delta chunk → other bank          — overlaps with kernel
 *   wait kernel done
 * After all chunks finish, DMA the complete OUTPUT bank to DRAM once.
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
    volatile uint8_t  * DmaFlags    = (uint8_t  *)(DMA_Flags);
    volatile uint64_t * DmaRdAddr   = (uint64_t *)(DMA_RdAddr);
    volatile uint64_t * DmaWrAddr   = (uint64_t *)(DMA_WrAddr);
    volatile uint32_t * DmaCopyLen  = (uint32_t *)(DMA_CopyLen);
    uint32_t chunk_start;
    uint32_t which    = 0;
    uint64_t nxt_ptr  = deltas_addr + (uint64_t)CHUNK_SIZE * DELTA_BYTES;

    /* Retained for compatibility with the existing TOP PIO layout. */
    (void)anchors_addr;

    /* Pre-load the first delta chunk. */
    *DmaRdAddr  = deltas_addr;
    *DmaWrAddr  = DELTAS_A;
    *DmaCopyLen = CHUNK_SIZE * DELTA_BYTES;
    *DmaFlags   = DEV_INIT;
    while ((*DmaFlags & DEV_INTR) != DEV_INTR);

    /* Clear any stale DEV_INTR that arrived before the loop starts. */
    *DeltaFlags = 0x00;

    #pragma nounroll
    for (chunk_start = 0; chunk_start < N_DETECTIONS;
         chunk_start += CHUNK_SIZE) {
        uint32_t count      = N_DETECTIONS - chunk_start;
        uint32_t next_start = chunk_start + CHUNK_SIZE;

        if (count > CHUNK_SIZE)
            count = CHUNK_SIZE;

        /* Pack chunk start, count, and A/B selection into one argument. */
        uint32_t packed_config = (chunk_start << CONFIG_INDEX_SHIFT)
                               | (count << CONFIG_COUNT_SHIFT)
                               | which;
        *DeltaConfig = packed_config;
        while (*DeltaConfig != packed_config);
        *DeltaFlags  = DEV_INIT;

        /* While the kernel runs, pre-load the next delta chunk. */
        if (next_start < N_DETECTIONS) {
            uint32_t next_count = N_DETECTIONS - next_start;
            if (next_count > CHUNK_SIZE)
                next_count = CHUNK_SIZE;

            *DmaRdAddr  = nxt_ptr;
            *DmaWrAddr  = which ? DELTAS_A : DELTAS_B;
            *DmaCopyLen = next_count * DELTA_BYTES;
            *DmaFlags   = DEV_INIT;
            nxt_ptr    += (uint64_t)CHUNK_SIZE * DELTA_BYTES;
            while ((*DmaFlags & DEV_INTR) != DEV_INTR);
        }

        /* Wait for kernel to finish */
        while ((*DeltaFlags & DEV_INTR) != DEV_INTR);
        *DeltaFlags = 0x00;  /* clear for next invocation */

        which ^= 1;
    }

#ifndef SKIP_OUTPUT_DMA
    /* Copy all accumulated output rows back to DRAM in one transaction. */
    *DmaRdAddr  = OUTPUT;
    *DmaWrAddr  = output_addr;
    *DmaCopyLen = N_DETECTIONS * OUTPUT_BYTES;
    *DmaFlags   = DEV_INIT;
    while ((*DmaFlags & DEV_INTR) != DEV_INTR);
#endif
}
