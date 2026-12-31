#include "hw_defines.h"

/*
 * top — double-buffer orchestration controller
 * ---------------------------------------------
 * Processes N_DETECTIONS detections one at a time using two DELTAS/OUTPUT
 * register bank pairs (A and B).  While the kernel runs on one bank, the DMA
 * loads the next detection into the other bank, hiding transfer latency.
 *
 * Pipeline per detection i:
 *   start kernel(i & 1)           — processes DELTAS_A or DELTAS_B
 *   DMA deltas[i+1] → other bank  — overlaps with kernel (skipped on last)
 *   wait kernel done
 *   DMA output bank → DRAM[i]
 *
 * ANCHORS is loaded once before the loop; it never changes.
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
    uint32_t i;

    /* Load shared anchor once */
    *DmaRdAddr  = anchors_addr;
    *DmaWrAddr  = ANCHORS;
    *DmaCopyLen = ANCHORSSIZE;
    *DmaFlags   = DEV_INIT;
    while ((*DmaFlags & DEV_INTR) != DEV_INTR);

    /* Pre-load detection 0 into DELTAS_A */
    *DmaRdAddr  = deltas_addr;
    *DmaWrAddr  = DELTAS_A;
    *DmaCopyLen = DELTASSIZE;
    *DmaFlags   = DEV_INIT;
    while ((*DmaFlags & DEV_INTR) != DEV_INTR);

    #pragma nounroll
    for (i = 0; i < N_DETECTIONS; i++) {
        uint32_t which      = i & 1;
        uint64_t cur_output = which ? OUTPUT_B : OUTPUT_A;
        uint64_t nxt_bank   = which ? DELTAS_A : DELTAS_B;

        /* Start kernel on current buffer */
        *DeltaConfig = which;
        *DeltaFlags  = DEV_INIT;

        /* While kernel runs, pre-load next detection into the other bank */
        if (i + 1 < N_DETECTIONS) {
            *DmaRdAddr  = deltas_addr + (uint64_t)(i + 1) * DELTASSIZE;
            *DmaWrAddr  = nxt_bank;
            *DmaCopyLen = DELTASSIZE;
            *DmaFlags   = DEV_INIT;
            while ((*DmaFlags & DEV_INTR) != DEV_INTR);
        }

        /* Wait for kernel to finish */
        while ((*DeltaFlags & DEV_INTR) != DEV_INTR);

        /* DMA output back to DRAM */
        *DmaRdAddr  = cur_output;
        *DmaWrAddr  = output_addr + (uint64_t)i * OUTPUTSIZE;
        *DmaCopyLen = OUTPUTSIZE;
        *DmaFlags   = DEV_INIT;
        while ((*DmaFlags & DEV_INTR) != DEV_INTR);
    }
}
