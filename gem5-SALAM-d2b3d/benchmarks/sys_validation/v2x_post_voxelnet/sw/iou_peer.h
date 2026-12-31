#ifndef IOU_PEER_H
#define IOU_PEER_H

// iou_stage / iou_top drivers -- two hardware orchestrators, mirroring the
// role `top` plays for delta_to_boxes3d:
//
//   iou_stage (hw/iou_stage.c) fires ONCE per frame, before any pair work.
//   It DMAs every CAV's real survivor-box array (main.cpp's
//   iou_real_boxes/iou_real_box_count, from an actual post-process run --
//   see iou_boxes.h) into a single local SPM bank (IOU_ALL_BOXES), one
//   fixed-width slot per CAV.
//
//   iou_top (hw/iou_top.c) fires once per (k,j) CAV pair (same granularity
//   `top` is fired once per CAV), and fires iou_peer exactly ONCE per
//   pair (not once per query box -- an earlier version did that and paid
//   33,120 individual PIO handshakes for a 16-CAV/~138-box workload,
//   whose fixed per-fire overhead dominated the runtime ~20x over even
//   though iou_peer's own compute time was small). iou_peer's cycle
//   formula already covers the whole nk*nj comparison matrix for the
//   pair in one shot, so one fire per pair is both correct and matches
//   top/delta_to_boxes3d's per-chunk (not per-box) firing granularity.
//
// Earlier versions tried, in order: (1) the CPU driving a NoncoherentDma
// directly -- hung on the very first CPU-issued write; (2) iou_top
// DMA-refetching both CAVs' boxes from DRAM on every single pair fire --
// worked, but with K CAVs there are only K distinct box arrays and
// K*(K-1) pairs, so re-DMAing per pair re-read the same ~K small DRAM
// addresses hundreds of times in tight succession; this hit a gem5
// snoop-filter panic ("SF value ... missing the original request" in
// updateSnoopResponse), which turned out NOT to be about repetition --
// staging once per frame (this version's DMA pattern) still hit the exact
// same panic on dma_iou's very first-ever transfer. Root cause: boot.s
// maps DRAM Normal Cacheable Shareable ("CPU caches are snooped"), and
// g_cav_boxes/g_cav_box_count are written by the CPU (mask_chunk())
// moments before iou_stage fires -- almost certainly still dirty in the
// CPU's D-cache when dma_iou's non-coherent read arrives, and snooping
// that hits a gem5-core bookkeeping bug. (3) Explicit SW cache
// clean+invalidate before the DMA read -- didn't help either: on
// Shareable memory the cache-maintenance op itself broadcasts to the
// coherent fabric, which hit a different variant of the same
// snoop-filter bug. The actual fix: g_cav_boxes/g_cav_box_count are now
// placed in a dedicated Normal Non-Cacheable region (see boot.ld's
// .noncache section and boot.s's MMU mapping for 0xA1000000) instead of
// the normal Cacheable/Shareable DRAM -- the CPU never holds a line for
// non-cacheable memory, so there's nothing to snoop and the whole class
// of bug is structurally avoided rather than triggered differently.
//
// The outer k/j loop, per-pair bookkeeping, and the final
// pow(agreement, gamma) stay on the CPU, same division of labor as the
// original C++ reference (caching removed, see compute_iou_peer_weights_hw).

#include <math.h>
#include <stdint.h>

#include "../v2x_post_clstr_hw_defines.h"

// Local IOU_ALL_BOXES per-CAV slot width and real observed max
// survivors/CAV -- single source of truth, also used by main.cpp to size
// g_cav_boxes and by hw/iou_stage.c + hw/iou_top.c (kept in sync there
// manually since hw/ kernels don't include this header).
#define IOU_PEER_MAX_BOXES  256
#define IOU_MAX_QUERY_BOXES 200

typedef struct { float box[4]; } IouBox;   // [x0, x1, y0, y1] axis-aligned

// ---- iou_stage PIO (PIOSize=21) ----
//   IOU_STAGE+0  : flags            (uint8_t)
//   IOU_STAGE+1  : boxes_base_addr  (uint64_t slot, CPU writes low 32
//                                    bits only -- addresses are 32-bit on
//                                    this platform, and a genuine 8-byte
//                                    CPU-issued PIO store hangs; see
//                                    IouTopK's comment below for the same
//                                    pattern proven in `top`'s own
//                                    DELTAS_ADDR/main.cpp)
//   IOU_STAGE+9  : counts_base_addr (uint64_t slot, same convention)
//   IOU_STAGE+17 : K                (uint32_t, CAV count this frame)
volatile uint8_t  * iou_stage          = (uint8_t  *)(IOU_STAGE);
volatile uint32_t * IouStageBoxesAddr  = (uint32_t *)(IOU_STAGE + 1);
volatile uint32_t * IouStageCountsAddr = (uint32_t *)(IOU_STAGE + 9);
volatile uint32_t * IouStageK          = (uint32_t *)(IOU_STAGE + 17);

// Bumped by the ISR once, when iou_stage's single per-frame fire completes.
extern "C" volatile int iou_stage_done;

// ---- iou_top PIO (PIOSize=21) ----
//   IOU_TOP+0  : flags        (uint8_t)
//   IOU_TOP+1  : k            (uint32_t, query CAV index)
//   IOU_TOP+5  : j            (uint32_t, comparison CAV index)
//   IOU_TOP+9  : nk           (uint32_t, query box count)
//   IOU_TOP+13 : nj           (uint32_t, comparison box count)
//   IOU_TOP+17 : pair_sum_out (float32, written by iou_top)
volatile uint8_t  * iou_top      = (uint8_t  *)(IOU_TOP);
volatile uint32_t * IouTopK      = (uint32_t *)(IOU_TOP + 1);
volatile uint32_t * IouTopJ      = (uint32_t *)(IOU_TOP + 5);
volatile uint32_t * IouTopNk     = (uint32_t *)(IOU_TOP + 9);
volatile uint32_t * IouTopNj     = (uint32_t *)(IOU_TOP + 13);
volatile float    * IouTopSumOut = (float    *)(IOU_TOP + 17);

// Bumped by the ISR once per (k,j) pair fire; see isr.c.
extern "C" volatile int iou_top_stage;

// Fired once per frame, before any iou_top_fire calls. boxes_base must be
// the flat base of a [K][IOU_MAX_QUERY_BOXES] IouBox array (g_cav_boxes in
// main.cpp); counts_base the base of a K-int array (g_cav_box_count).
static inline void iou_stage_fire(const IouBox * boxes_base,
                                   const int * counts_base, int K,
                                   int fired) {
    *IouStageBoxesAddr  = (uint32_t)(uintptr_t)boxes_base;
    *IouStageCountsAddr = (uint32_t)(uintptr_t)counts_base;
    *IouStageK          = (uint32_t)K;

    *iou_stage = 0x01;
    while (iou_stage_done < fired) { }
}

// One (k,j) pair: fires iou_top, which reads CAV k's staged query boxes
// out of local SPM and times the comparison against CAV j's nj count.
// Blocks on the interrupt. Returns the summed best-IoU contribution for
// this pair (the desktop reference's `pair_contribution`).
static inline float iou_top_fire(int k, int j, int nk, int nj, int fired) {
    *IouTopK  = (uint32_t)k;
    *IouTopJ  = (uint32_t)j;
    *IouTopNk = (uint32_t)nk;
    *IouTopNj = (uint32_t)nj;

    *iou_top = 0x01;
    while (iou_top_stage < fired) { }

    return *IouTopSumOut;
}

// Bare-metal port of compute_iou_peer_weights (caching removed). Called
// from main.cpp once per frame, after the per-CAV top/delta+masking loop.
// boxes_base/box_count come from iou_real_boxes/iou_real_box_count
// (iou_boxes.h), a real per-CAV survivor-box dataset from an actual
// post-process run -- independent of this benchmark's still-synthetic
// delta/masking phase (see iou_boxes.h's file header).
static inline void compute_iou_peer_weights_hw(
    const IouBox * boxes_base, const int * box_count, int K,
    float gamma, float eps,
    float * agreement_out, int * total_iou_ops_out, int * max_peer_compared_out)
{
    int total_iou_ops     = 0;
    int max_peer_compared = 0;

    // boxes_base/box_count live in the non-cacheable scratch region (see
    // file header comment) -- no cache maintenance needed before dma_iou
    // reads them; the CPU never held a line for them in the first place.
    int stage_fired = iou_stage_done + 1;
    iou_stage_fire(boxes_base, box_count, K, stage_fired);

    int fired = iou_top_stage;   // local copy; bumped once per pair fire

    for (int k = 0; k < K; ++k) {
        int nk = box_count[k];
        if (nk == 0) { agreement_out[k] = 0.f; continue; }

        float total_iou = 0.f;
        int   count     = 0;

        for (int j = 0; j < K; ++j) {
            if (j == k) continue;
            int nj = box_count[j];
            if (nj == 0) continue;
            if (nj > max_peer_compared) max_peer_compared = nj;

            fired++;
            float pair_sum = iou_top_fire(k, j, nk, nj, fired);

            total_iou += pair_sum;
            count += nk;
            total_iou_ops += nk * nj;
        }

        float raw = (count > 0) ? (total_iou / count) : 0.f;
        float clamped = raw > eps ? raw : eps;
        agreement_out[k] = powf(clamped, gamma);
    }

    *total_iou_ops_out     = total_iou_ops;
    *max_peer_compared_out = max_peer_compared;
}

#endif /* IOU_PEER_H */
