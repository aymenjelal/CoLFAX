#ifndef WBF_PEER_H
#define WBF_PEER_H

// wbf_top driver -- hardware orchestrator for weighted_boxes_fusion's
// find_matching_box_fast_hw (wbf_utils.cpp), mirroring iou_top/iou_peer's
// split exactly: wbf_top.c (synthesized hardware) reuses iou_peer's
// IouPeerUnit SimObject for timing (config.yml's wbf_peer block:
// PipelineStages=17, BoxesPerCycle=8, identical to iou_peer).
//
// Fired once per LABEL GROUP (not once per box): charges hardware cycles
// for that group's aggregate comparison count in one shot, exactly like
// iou_top_fire charges cycles for a pair's whole nk*nj matrix in one shot.
// An earlier per-box design fired this 194 times for a 3-CAV/194-box frame
// (vs iou_top's 6 fires for the same frame's pairs) and paid ~30x the
// fixed per-fire overhead for no real compute benefit -- see wbf_top.c's
// header for the full story.
//
// wbf_top's compute side only models the accelerated find_matching_box_
// fast_hw part -- there's no real per-label box data and no CPU-side
// match/merge decision (main.cpp's caller is a synthetic placeholder that
// derives num_comparisons from the frame's real survivor count via the
// triangular-number worst case, not real geometry). To make the COMPUTE
// side real (not just the memory traffic below), the caller would need,
// at minimum, real per-frame per-label GROUP SIZES (how many boxes
// actually fall in each label after prefilter_boxes) to replace the even
// synthetic split -- real per-box label/score/coordinates (already
// available via gen_wbf_boxes.py/wbf_boxes.h, generated from
// sw/framesets/*/wbf_input_dump_N.csv) are only needed on top of that if
// real match/merge decisions (not just real group sizes) are wanted too.
//
// wbf_stage (hw/wbf_stage.c) DOES use that real per-box data already: it
// DMAs every CAV's real WBF input boxes into local SPM once per frame,
// mirroring iou_stage exactly, so the *memory-bandwidth* cost of moving
// this data is real even while the compute side above stays synthetic.

#include <stdint.h>

#include "../v2x_post_clstr_hw_defines.h"

// Per-CAV WBF_BOXES slot width -- single source of truth, also used by
// main.cpp's real per-label tally and by hw/wbf_stage.c (kept in sync
// there manually since hw/ kernels don't include this header). Must match
// gen_wbf_boxes.py's blob stride.
#define WBF_MAX_QUERY_BOXES 256

// ---- wbf_stage PIO (PIOSize=21) ----
//   WBF_STAGE+0  : flags            (uint8_t)
//   WBF_STAGE+1  : boxes_base_addr  (uint64_t slot, CPU writes low 32
//                                    bits only -- addresses are 32-bit on
//                                    this platform, and a genuine 8-byte
//                                    CPU-issued PIO store hangs; see
//                                    iou_peer.h's IouTopK comment for the
//                                    same pattern)
//   WBF_STAGE+9  : counts_base_addr (uint64_t slot, same convention)
//   WBF_STAGE+17 : K                (uint32_t, CAV count this frame)
volatile uint8_t  * wbf_stage          = (uint8_t  *)(WBF_STAGE);
volatile uint32_t * WbfStageBoxesAddr  = (uint32_t *)(WBF_STAGE + 1);
volatile uint32_t * WbfStageCountsAddr = (uint32_t *)(WBF_STAGE + 9);
volatile uint32_t * WbfStageK          = (uint32_t *)(WBF_STAGE + 17);

// Bumped by the ISR once, when wbf_stage's single per-frame fire completes.
extern "C" volatile int wbf_stage_done;

// ---- wbf_top PIO (PIOSize=5) ----
//   WBF_TOP+0 : flags           (uint8_t)
//   WBF_TOP+1 : num_comparisons (uint32_t, this label group's total)
volatile uint8_t  * wbf_top           = (uint8_t  *)(WBF_TOP);
volatile uint32_t * WbfTopComparisons = (uint32_t *)(WBF_TOP + 1);

// Bumped by the ISR once per wbf_top fire (one label group); see isr.c.
extern "C" volatile int wbf_top_stage;

// Fired once per frame, before any wbf_group_fire calls. boxes_base must be
// the flat base of wbf_boxes.h's wbf_real_boxes ([K][WBF_MAX_QUERY_BOXES][6]
// float32); counts_base the base of wbf_real_box_count (a K-int array).
static inline void wbf_stage_fire(const float * boxes_base,
                                    const int * counts_base, int K,
                                    int fired) {
    *WbfStageBoxesAddr  = (uint32_t)(uintptr_t)boxes_base;
    *WbfStageCountsAddr = (uint32_t)(uintptr_t)counts_base;
    *WbfStageK          = (uint32_t)K;

    *wbf_stage = 0x01;
    while (wbf_stage_done < fired) { }
}

// One label group: times the match search against `num_comparisons` total
// comparisons. Blocks on the interrupt; return value (best_iou_out) is
// never real, timing only, so nothing to return here.
static inline void wbf_group_fire(uint32_t num_comparisons, int fired) {
    *WbfTopComparisons = num_comparisons;
    *wbf_top           = 0x01;
    while (wbf_top_stage < fired) { }
}

#endif /* WBF_PEER_H */
