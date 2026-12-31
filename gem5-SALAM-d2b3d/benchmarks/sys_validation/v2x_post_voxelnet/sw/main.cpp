// Masking mode -- define exactly ONE (or none = OVERLAP). The terminal
// banner prints which mode the binary was built in.
//   (none)           OVERLAP: CPU masks each chunk as it drains
//   SEQUENTIAL_MASK  all accelerator work first, then all masking (Jetson-style)
//   NO_MASK          accelerator only, no CPU masking (pure accel timing)
// #define SEQUENTIAL_MASK
// #define NO_MASK
// (none defined) -> OVERLAP: CPU masks each chunk as it drains, on the
// Jetson-calibrated CPU config now applied via run_system.sh CALIB_OPTS.

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "bench.h"
#include "../../../common/m5ops.h"
#include "../v2x_post_clstr_hw_defines.h"
#include "frames.h"
#include "mask_project.h"    // real mask+project kernel (pure C, cosf/sinf)
#include "iou_peer.h"        // IoU peer-weight accelerator driver
#include "iou_boxes.h"        // real per-CAV survivor boxes (gen_iou_boxes.py)
#include "wbf_peer.h"         // WBF box-matching accelerator driver
#include "wbf_boxes.h"        // real per-CAV WBF input boxes (gen_wbf_boxes.py)
#include "nms_fusion.h"       // real nms_rotated() port (reuses iou_top/iou_peer)

#if BOXES_PER_CAV != N_DETECTIONS
#error "frames.h BOXES_PER_CAV must match N_DETECTIONS in defines.h"
#endif

// Both headers are generated per frameset (gen_frames.py / gen_iou_boxes.py
// / gen_wbf_boxes.py). frames.h's TOTAL_CAVS counts every CAV that
// transmitted raw sensor data for the frame; IOU_REAL_TOTAL_CAVS/
// WBF_REAL_TOTAL_CAVS only cover the (possibly smaller) subset that had
// real post-processed detections survive into the IoU/WBF dumps -- a CAV
// present in frames.h but absent from the real per-CAV arrays legitimately
// had zero real detections, and correctly reads back 0 downstream
// (iou_real_box_count[16] is zero-padded past whatever's initialized; the
// WBF tally only ever loops WBF_REAL_TOTAL_CAVS entries, never TOTAL_CAVS).
// So real <= total is fine; real > total would mean the real data claims
// more CAVs than the frame physically has, which can only be a stale copy.
#if IOU_REAL_TOTAL_CAVS > TOTAL_CAVS
#error "iou_boxes.h claims more CAVs than frames.h TOTAL_CAVS (stale frameset copy?)"
#endif

#if WBF_REAL_TOTAL_CAVS > TOTAL_CAVS
#error "wbf_boxes.h claims more CAVs than frames.h TOTAL_CAVS (stale frameset copy?)"
#endif

// DRAM scratch for accelerator output. The embedded frame data lives in
// .data starting at 0x80000000 (see boot.ld) and is tens of MB, so scratch
// sits far above the ELF image.
#define BASE  0xA0000000

#define CHUNKS_PER_CAV  ((N_DETECTIONS + CHUNK_SIZE - 1) / CHUNK_SIZE)
// PROB_FIELD is defined in mask_project.h
#define SCORE_THRESHOLD_Q16 ((int32_t)(0.2f * FIXED_ONE))   // matches meta.txt score_threshold=0.2

// CAV-level double-buffering of this scratch (to let CAV c+1's
// accelerator work start while the CPU is still masking CAV c's backlog)
// was tried and reverted: a cacheable second buffer hit a gem5 snoop-
// filter panic on dma_out's first write to it (coherent_xbar.hh's DMA-
// connected bus falsely claims isSnooping()=true); moving that buffer to
// .noncache fixed the crash but introduced a silent data-visibility bug
// (masking sometimes read stale pre-injection data there, undercounting
// real survivors) that a DMB didn't fix either -- both point at
// under-modeled non-cacheable-memory/DMA interactions in gem5's memory
// system, not something fixable from application code. Single buffer,
// reused sequentially, as before.

// Per-CAV projection transform (4x4 row-major). Values do not affect timing
// (the matrix multiply is data-independent); a fixed plausible transform is
// used since the FixedLatencyUnit produces no real per-CAV pose.
static const float g_transform[16] = {
    1.f, 0.f, 0.f, 0.5f,
    0.f, 1.f, 0.f, 0.5f,
    0.f, 0.f, 1.f, 0.5f,
    0.f, 0.f, 0.f, 1.f
};

// TOP PIO register layout (PIOSize=25):
//   TOP+0  : flags (uint8_t)
//   TOP+1  : deltas_addr  (uint64_t DRAM pointer)
//   TOP+9  : anchors_addr (uint64_t DRAM pointer)
//   TOP+17 : output_addr  (uint64_t DRAM pointer)
volatile uint8_t  * top          = (uint8_t  *)(TOP);
volatile uint32_t * DELTAS_ADDR  = (uint32_t *)(TOP + 1);
volatile uint32_t * ANCHORS_ADDR = (uint32_t *)(TOP + 9);
volatile uint32_t * OUTPUT_ADDR  = (uint32_t *)(TOP + 17);

// Monotonic count of dma_out completions, exposed as a readable register.
volatile uint32_t * DMA_DONE     = (uint32_t *)(DMA_OUT_DoneCount);

// Set by the ISR on each dma_out IRQ 96 (coalescing-tolerant wake-up).
extern "C" volatile int chunk_ready;

// Survivor accumulator (also a sink preventing dead-code elimination).
volatile int g_survivors;

// The IoU peer-weight stage's input (iou_real_boxes/iou_real_box_count) is
// no longer sourced from the CPU's own masking output -- it's a real,
// compile-time-constant per-CAV survivor-box dataset from an actual
// post-process run (see iou_boxes.h / gen_iou_boxes.py), decoupled from
// this benchmark's still-synthetic delta/masking phase (delta_to_boxes3d
// is a FixedLatencyUnit black box with no real scores -- see
// inject_test_survivors() below). Being compile-time constant and never
// CPU-written at runtime, it lives in ordinary cacheable .data (like
// frames_input) -- no non-cacheable placement needed, unlike the earlier
// CPU-written g_cav_boxes this replaced (see iou_peer.h's file header for
// why that mattered when the data WAS CPU-written).

// IoU peer-weight tuning. Not given explicit values by the desktop
// reference's caller -- these are placeholders, replace with the real ones.
#define IOU_GAMMA 1.0f
#define IOU_EPS   1e-6f

// Bounds for the real per-label tally below (main.cpp's real per-label
// group-size derivation over wbf_real_boxes) -- generous enough to cover
// every real dataset seen so far (currently always 1 distinct label).
#define WBF_MAX_LABELS 16

// TEST-ONLY: delta_to_boxes3d is a FixedLatencyUnit black box -- it never
// writes real values into `out` (no functional math, timing model only),
// so mask_project_chunk() would never find real survivors without this.
// Forces PROB_FIELD above threshold for exactly iou_real_box_count[c]
// boxes per CAV (spread evenly across its chunks), so masking projects
// precisely the real per-CAV survivor workload -- the same counts the IoU
// stage compares (iou_boxes.h). An earlier fixed-stride version injected
// a uniform ~137/CAV, which at low CAV counts did several times the real
// projection work and pushed CPU masking past the accelerator's per-chunk
// cadence (breaking the overlap) purely as a test artifact. Box geometry
// is whatever the accelerator left it as (zeros) -- irrelevant here, since
// this only exercises masking's TIMING/branching, not correctness.
// Remove (or #ifdef out) once genData()/the accelerator produce real scores.

// Per-CAV injection quotas, snapshotted from iou_real_box_count once per
// frame (untimed, before m5_reset_stats) into ordinary cacheable memory.
// The hot masking path must NOT read iou_real_box_count directly: it lives
// in the non-cacheable region, and an uncacheable load is non-speculative
// on the O3 CPU (serializes at commit) -- reading it inside mask_chunk()
// measurably inflated every chunk's cost. quota = base + (chunk < rem).
static int g_inj_base[TOTAL_CAVS];
static int g_inj_rem[TOTAL_CAVS];

static inline void inject_snapshot_quotas(int K) {
    for (int c = 0; c < K; c++) {
        int count = iou_real_box_count[c];
        g_inj_base[c] = count / CHUNKS_PER_CAV;
        g_inj_rem[c]  = count % CHUNKS_PER_CAV;
    }
}

static inline void inject_test_survivors(int32_t * out, int cav_chunk,
                                          int cav_slot) {
    int start = cav_chunk * CHUNK_SIZE;
    int n = N_DETECTIONS - start;
    if (n > CHUNK_SIZE) n = CHUNK_SIZE;

    // This chunk's share of the CAV's real survivor count: base quota
    // everywhere, first rem chunks carry one extra (see snapshot above).
    int quota = g_inj_base[cav_slot] + (cav_chunk < g_inj_rem[cav_slot]);
    if (quota <= 0) return;
    if (quota > n) quota = n;

    int stride = n / quota;
    for (int i = 0; i < quota; i++) {
        int32_t * box = out + (size_t)(start + i * stride) * N_OUTPUT_FIELDS;
        box[PROB_FIELD] = (int32_t)(0.9f * FIXED_ONE);   // well above SCORE_THRESHOLD_Q16
    }
}

// Mask + project one chunk using the REAL kernel (mask_project.h): threshold
// the score field, then rotate+transform the 8 corners of each survivor.
// (The IoU stage no longer reads its input from this pass -- see
// iou_boxes.h -- so mp_out2d's per-survivor 2D boxes are only used for the
// g_survivors statistic here, not copied out anywhere.)
static inline void mask_chunk(int32_t * out, int cav_chunk, int cav_slot) {
    inject_test_survivors(out, cav_chunk, cav_slot);
    int K = mask_project_chunk(out, cav_chunk, g_transform,
                               1 /* hwl */, SCORE_THRESHOLD_Q16);
    g_survivors += K;
}

int main(void) {
    int32_t * output = (int32_t *)(BASE);

    stage = 0;
    int fired   = 0;
    int cav_idx = 0;

#if defined(NO_MASK)
    const char * mode = "NO_MASK (accelerator only, no CPU masking)";
#elif defined(SEQUENTIAL_MASK)
    const char * mode = "SEQUENTIAL (all accel, then all masking -- Jetson-style baseline)";
#else
    const char * mode = "OVERLAP (CPU masks each chunk as it drains)";
#endif
    printf("%s run: %d frames, %d CAVs total, %d boxes/CAV, %d chunks/CAV, "
           "sigmoid fused\n",
           mode, NUM_FRAMES, TOTAL_CAVS, BOXES_PER_CAV, CHUNKS_PER_CAV);

    // Anchors are generated inside the accelerator; the output scratch is
    // reused across (sequential) CAVs.
    *ANCHORS_ADDR = 0;
    *OUTPUT_ADDR  = (uint32_t)(uintptr_t)output;

    for (int f = 0; f < NUM_FRAMES; f++) {
        printf("Frame %d (id f%06d, %d CAVs) start\n",
               f, frame_id[f], frame_cav_count[f]);
        int masked_frame = 0;
        // Snapshot injection quotas from the non-cacheable iou_real_box_count
        // once, up front, before timing starts -- see inject_snapshot_quotas.
        inject_snapshot_quotas(frame_cav_count[f]);
        m5_reset_stats();

        for (int c = 0; c < frame_cav_count[f]; c++, cav_idx++) {
            const int32_t * input = frames_input
                + (size_t)cav_idx * N_DETECTIONS * N_DELTA_FIELDS;

            uint32_t base_done = *DMA_DONE;   // monotonic baseline for this CAV
            int masked = 0;                   // chunks masked this CAV
            chunk_ready = 0;

            *DELTAS_ADDR = (uint32_t)(uintptr_t)input;
            fired++;
            *top = 0x01;

#if defined(NO_MASK) || defined(SEQUENTIAL_MASK)
            // No in-loop masking: just wait for the accelerator. NO_MASK
            // never masks (pure accelerator timing); SEQUENTIAL_MASK defers
            // all masking until every CAV in the frame is done (below).
            while (stage < fired) { }
#else
            // Overlap: mask output chunks as they drain, while the
            // accelerator keeps producing later chunks.
            while (stage < fired) {
                if (chunk_ready) {
                    chunk_ready = 0;
                    int ready = (int)(*DMA_DONE - base_done);
                    while (masked < ready) mask_chunk(output, masked++, c);
                }
            }
            // CAV done (IRQ 68): the final chunk may have drained right at
            // the end -- flush whatever remains.
            int ready = (int)(*DMA_DONE - base_done);
            while (masked < ready) mask_chunk(output, masked++, c);
#endif
            masked_frame += masked;
        }

#ifdef SEQUENTIAL_MASK
        // Every CAV's delta+sigmoid is done; only now does the CPU mask.
        // Same total work as the overlap path, but fully serialized after
        // the accelerator -- this is the Jetson-style baseline.
        for (int c = 0; c < frame_cav_count[f]; c++)
            for (int k = 0; k < CHUNKS_PER_CAV; k++) {
                mask_chunk(output, k, c);
                masked_frame++;
            }
#endif

        // Close out the delta/masking window and open a fresh one for the
        // IoU stage, so a single run's stats.txt gives a directly
        // observable split (dump 1 = delta+masking, dump 2 = IoU
        // staging+peer-weight) instead of one figure covering both.
        m5_dump_stats();
        m5_reset_stats();

        // IoU peer-weight stage: whole-frame post-pass over every CAV's
        // real survivor boxes from an actual post-process run (iou_boxes.h),
        // not this benchmark's still-synthetic masking output -- see
        // iou_boxes.h's file header.
        {
            float agreement[IOU_REAL_TOTAL_CAVS];
            int total_iou_ops = 0, max_peer_compared = 0;
            compute_iou_peer_weights_hw(
                (const IouBox *)iou_real_boxes, iou_real_box_count,
                IOU_REAL_TOTAL_CAVS, IOU_GAMMA, IOU_EPS,
                agreement, &total_iou_ops, &max_peer_compared);

            printf("  [IoU peer weight] total IoU comparisons: %d\n",
                   total_iou_ops);
            printf("  [IoU peer weight] max boxes a single box was "
                   "compared against: %d\n", max_peer_compared);
        }

        // Close out the IoU window and open a fresh one for WBF, same
        // reasoning as the delta/masking -> IoU split above.
        m5_dump_stats();
        m5_reset_stats();

        // Real per-frame WBF box staging: DMAs every CAV's real WBF input
        // boxes (wbf_boxes.h, gen_wbf_boxes.py) into local SPM, once per
        // frame -- see hw/wbf_stage.c. Models the real memory-bandwidth
        // cost of this data movement even though the compute stage below
        // is still synthetic.
        {
            int stage_fired = wbf_stage_done + 1;
            wbf_stage_fire((const float *)wbf_real_boxes, wbf_real_box_count,
                            WBF_REAL_TOTAL_CAVS, stage_fired);
        }

        // Real per-label group-size tally, over the same real boxes just
        // staged above: reads each box's real label field and counts how
        // many real boxes fall in each distinct label, across all CAVs --
        // pure bookkeeping (read a field, increment a counter), not the
        // real match/merge geometry find_matching_box_fast_hw performs.
        // Feeds wbf_top/wbf_peer a real group size `n` per fire, using the
        // worst-case ("every box becomes a new cluster, no merges")
        // comparison count for that real n: resident grows 0,1,2,...,n-1
        // across n boxes, so total comparisons is the triangular number
        // n*(n-1)/2. See wbf_peer.h's header for what more (if anything)
        // would be needed to make the comparison count itself real too.
        {
            static int label_ids[WBF_MAX_LABELS];
            static int label_count[WBF_MAX_LABELS];
            int num_labels = 0;

            for (int c = 0; c < WBF_REAL_TOTAL_CAVS; c++) {
                int n = wbf_real_box_count[c];
                if (n > WBF_MAX_QUERY_BOXES) n = WBF_MAX_QUERY_BOXES;
                const float * rows = wbf_real_boxes +
                    (size_t)c * WBF_MAX_QUERY_BOXES * 6;

                for (int i = 0; i < n; i++) {
                    int label = (int)rows[(size_t)i * 6];

                    int bucket = -1;
                    for (int b = 0; b < num_labels; b++)
                        if (label_ids[b] == label) { bucket = b; break; }
                    if (bucket == -1) {
                        if (num_labels >= WBF_MAX_LABELS) continue;
                        bucket = num_labels++;
                        label_ids[bucket] = label;
                        label_count[bucket] = 0;
                    }
                    label_count[bucket]++;
                }
            }

            int wbf_fired = wbf_top_stage;
            for (int b = 0; b < num_labels; b++) {
                int n = label_count[b];
                uint32_t comparisons = (uint32_t)n * (n - 1) / 2;

                wbf_fired++;
                wbf_group_fire(comparisons, wbf_fired);
            }

            printf("  [WBF] label groups: %d, real group sizes derived "
                   "from %d CAVs\n", num_labels, WBF_REAL_TOTAL_CAVS);
        }

        // Close out the WBF window and open a fresh one for NMS, same
        // reasoning as the IoU -> WBF split above. NMS and WBF are
        // alternative post-processors in the real reference (never both
        // active at once) -- both are measured here, as separate stages,
        // purely for comparison.
        m5_dump_stats();
        m5_reset_stats();

        // Real per-frame NMS box staging: DMAs the same real per-CAV
        // survivor boxes WBF uses (wbf_real_boxes/wbf_real_box_count) into
        // NMS's own local SPM, once per frame -- see hw/nms_stage.c.
        {
            int stage_fired = nms_stage_done + 1;
            nms_stage_fire((const float *)wbf_real_boxes, wbf_real_box_count,
                            WBF_REAL_TOTAL_CAVS, stage_fired);
        }

        // Real nms_rotated() port: real sort + real greedy IoU filtering
        // on the CPU, charging iou_top/iou_peer (reused directly) for each
        // round's real comparison count -- see sw/nms_fusion.h.
        run_nms_stage(WBF_REAL_TOTAL_CAVS);

        m5_dump_stats();
        printf("Frame %d done, masked %d chunks (expect %d)\n",
               f, masked_frame, frame_cav_count[f] * CHUNKS_PER_CAV);
    }

    printf("All frames complete, survivors=%d\n", g_survivors);
    m5_exit();
}
