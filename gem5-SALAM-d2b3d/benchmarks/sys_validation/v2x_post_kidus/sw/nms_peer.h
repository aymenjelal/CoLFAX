#ifndef NMS_PEER_H
#define NMS_PEER_H

// nms_stage driver -- hardware orchestrator for the real reference's
// nms_rotated() (the non-WBF branch of VoxelPostprocessor::post_process):
// sort by score, repeatedly take the top-scoring remaining box, compare it
// against every other remaining box (intersection/union/IoU), and drop
// whichever ones exceed thresh_iou.
//
// Unlike wbf_top/wbf_peer, this does NOT reuse a new SimObject or even a
// new PIO-fireable compute accelerator -- the compute side reuses
// iou_top/iou_peer DIRECTLY (see iou_peer.h's iou_top_fire): iou_top.c
// already reduces to "take a total comparison count, fire iou_peer, done"
// once you note it discards k/j and only uses nk*nj, so calling
// `iou_top_fire(0, 0, N, 1, fired)` charges exactly N comparisons with
// zero new hardware surface. The real match/no-match decision (which
// remaining boxes get dropped) is made on the CPU with real geometry,
// exactly like WBF's real match/merge decision -- see sw/nms_fusion.h.
//
// nms_stage itself only handles the DMA/staging side (this file), mirroring
// wbf_stage exactly but with its own independent transfer -- NMS and WBF
// are alternative post-processors in the real reference (never both active
// at once), so NMS stages its own copy of the same real box data rather
// than assuming WBF's staging already happened.

#include <stdint.h>

#include "../v2x_post_clstr_hw_defines.h"

// Per-CAV NMS_BOXES slot width -- single source of truth, also used by
// sw/nms_fusion.h and by hw/nms_stage.c (kept in sync there manually since
// hw/ kernels don't include this header). Must match gen_wbf_boxes.py's
// blob stride (NMS reuses the exact same real box blob as WBF).
#define NMS_MAX_QUERY_BOXES 256

// ---- nms_stage PIO (PIOSize=21) ----
//   NMS_STAGE+0  : flags            (uint8_t)
//   NMS_STAGE+1  : boxes_base_addr  (uint64_t slot, CPU writes low 32
//                                    bits only -- addresses are 32-bit on
//                                    this platform, and a genuine 8-byte
//                                    CPU-issued PIO store hangs; see
//                                    iou_peer.h's IouTopK comment for the
//                                    same pattern)
//   NMS_STAGE+9  : counts_base_addr (uint64_t slot, same convention)
//   NMS_STAGE+17 : K                (uint32_t, CAV count this frame)
volatile uint8_t  * nms_stage          = (uint8_t  *)(NMS_STAGE);
volatile uint32_t * NmsStageBoxesAddr  = (uint32_t *)(NMS_STAGE + 1);
volatile uint32_t * NmsStageCountsAddr = (uint32_t *)(NMS_STAGE + 9);
volatile uint32_t * NmsStageK          = (uint32_t *)(NMS_STAGE + 17);

// Bumped by the ISR once, when nms_stage's single per-frame fire completes.
extern "C" volatile int nms_stage_done;

// Fired once per frame, before the real NMS port runs. boxes_base must be
// the flat base of wbf_boxes.h's wbf_real_boxes ([K][NMS_MAX_QUERY_BOXES][6]
// float32); counts_base the base of wbf_real_box_count (a K-int array) --
// reused directly, see file header for why that's the accurate choice.
static inline void nms_stage_fire(const float * boxes_base,
                                    const int * counts_base, int K,
                                    int fired) {
    *NmsStageBoxesAddr  = (uint32_t)(uintptr_t)boxes_base;
    *NmsStageCountsAddr = (uint32_t)(uintptr_t)counts_base;
    *NmsStageK          = (uint32_t)K;

    *nms_stage = 0x01;
    while (nms_stage_done < fired) { }
}

#endif /* NMS_PEER_H */
