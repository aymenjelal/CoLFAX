#!/usr/bin/env python3
"""
gen_wbf_boxes.py -- convert a real post-process run's per-CAV, already-
prefiltered WBF input dump (wbf_prefiltered_dump_N.csv) into a blob linked
into the gem5 bare-metal benchmark, feeding hw/wbf_stage.c's real DMA
staging and main.cpp's real per-label group-size tally (see wbf_peer.h's
header for the full design).

Input (one file per frameset, e.g. sw/framesets/cav8/wbf_prefiltered_dump_8.csv):
    cav_index,label,score,weight,x1,y1,x2,y2
    0,0,0.702,0.38823,22.0679,-29.3607,24.1136,-25.3029
    ...
One row per real box that already survived the real pipeline's
skip_box_thr filter -- i.e. exactly the boxes that would enter
weighted_boxes_fusion's grouping step. `cav_index` is 0-based, in the same
CAV ordering as this frameset's iou_boxes_N.csv (unlike the earlier
wbf_input_dump_N.csv, which used a real vehicle cav_id and needed its
ordering inferred by matching row content against iou_boxes_N.csv --
cav_index here is explicit, no inference needed). `weight` is a per-CAV
constant (one value per model/CAV in the real weighted_boxes_fusion()
call), not really a per-box field, despite being denormalized onto every
row here. x1,y1,x2,y2 are already in the same axis-aligned 2D form
mask_project.h's mp_out2d/gen_iou_boxes.py use.

Outputs (in --out-dir, default: alongside the input CSV):
    wbf_boxes.bin   float32 [TOTAL_CAVS][WBF_MAX_QUERY_BOXES][6], row
                    [label, score, x1, y1, x2, y2], zero-padded past each
                    CAV's real count.
    wbf_boxes.S     .incbin wrapper exposing wbf_real_boxes
    wbf_boxes.h     WBF_REAL_TOTAL_CAVS, wbf_real_box_count[], wbf_real_weight[],
                    extern decl
    nms_real_rounds.h  real per-round comparison counts for the NMS path
                    (see the NMS section below) -- precomputed here, on the
                    host, from the same rows already parsed for wbf_boxes,
                    since the real reference pools the exact same boxes
                    into both the wbf and NMS branches before branching on
                    post_processor_type.

WBF_MAX_QUERY_BOXES (256) must match sw/wbf_peer.h's constant.

---

NMS section: the on-device accelerator (iou_top/iou_peer, reused directly
for NMS -- see sw/nms_peer.h) is a pure cycle-counter -- it charges
`pipeline_stages + ceil(N/rate)` cycles for N comparisons, but never
computes real intersection/union/IoU values. To know the REAL N per round
(how many candidates survive each greedy pick, which changes how many
comparisons the next round makes), something has to run the real
nms_rotated() algorithm with real geometry. Doing that on the simulated
CPU would DOUBLE-CHARGE the area/IoU work: once as real CPU execution
time, again as the accelerator's charged cycles for the same computation.
So it's done here instead, once, on the host, at data-generation time --
the on-device CPU then just reads the real per-round comparison counts as
plain data and fires the accelerator with them, paying only for real
bookkeeping (looping, PIO), never for re-deriving geometry that's already
known.

Faithful port of the real nms_rotated(): sort by score descending
(equivalent result to the reference's ascending-sort-then-pop-back, just
expressed as descending-then-pop-front), then repeatedly take the top
remaining box, compare it against every other remaining box (real
intersection/union/IoU), and drop whichever meet/exceed thresh_iou.
Matches the reference exactly: no fire/round for the trailing kept box
once nothing remains to compare against. label/weight columns are ignored
here (NMS is class-agnostic and doesn't use weight).

Usage:
    ./gen_wbf_boxes.py --csv framesets/cav8/wbf_prefiltered_dump_8.csv \
        --out-dir framesets/cav8
"""
import argparse
import csv
import os
import sys
from collections import defaultdict

import numpy as np

WBF_MAX_QUERY_BOXES = 256  # must match sw/wbf_peer.h


def nms_box_area(x1, y1, x2, y2):
    return max(0.0, x2 - x1) * max(0.0, y2 - y1)


def nms_intersection_area(a, b):
    xA = max(a[0], b[0]); yA = max(a[1], b[1])
    xB = min(a[2], b[2]); yB = min(a[3], b[3])
    return max(0.0, xB - xA) * max(0.0, yB - yA)


def nms_real_rounds(boxes, iou_thresh):
    """boxes: [(score, x1,y1,x2,y2), ...]. Returns the list of REAL
    per-round comparison counts (one per kept box that still had
    candidates remaining -- mirrors nms_rotated exactly: no round for the
    trailing kept box once nothing remains to compare against)."""
    remaining = sorted(boxes, key=lambda b: b[0], reverse=True)
    rounds = []

    while remaining:
        picked = remaining.pop(0)
        if not remaining:
            break

        picked_area = nms_box_area(picked[1], picked[2], picked[3], picked[4])
        rounds.append(len(remaining))

        survivors = []
        for cand in remaining:
            inter = nms_intersection_area(picked[1:5], cand[1:5])
            cand_area = nms_box_area(cand[1], cand[2], cand[3], cand[4])
            uni = picked_area + cand_area - inter
            iou = inter / uni if uni > 1e-9 else 0.0
            if iou < iou_thresh:
                survivors.append(cand)
        remaining = survivors

    return rounds


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--csv", required=True)
    ap.add_argument("--out-dir", default=None)
    ap.add_argument("--nms-iou-thresh", type=float, default=0.5,
                     help="placeholder -- replace with the real "
                          "params_.nms_thresh once known")
    ap.add_argument("--skip-score-thr", type=float, default=0.001)
    args = ap.parse_args()
    out_dir = args.out_dir or os.path.dirname(os.path.abspath(args.csv))

    by_cav = defaultdict(list)
    weight_of = {}
    nms_pool = []   # pooled across all CAVs, class-agnostic, for the NMS path

    with open(args.csv, newline="") as f:
        for row in csv.DictReader(f):
            idx = int(row["cav_index"])

            w = float(row["weight"])
            if idx in weight_of and weight_of[idx] != w:
                sys.exit(f"cav_index {idx}: inconsistent weight "
                         f"{weight_of[idx]} vs {w} across rows -- expected "
                         "one constant weight per CAV")
            weight_of[idx] = w

            score = float(row["score"])
            x1, y1, x2, y2 = (float(row["x1"]), float(row["y1"]),
                               float(row["x2"]), float(row["y2"]))

            by_cav[idx].append((
                int(row["label"]), score, x1, y1, x2, y2,
            ))

            if score >= args.skip_score_thr and x1 < x2 and y1 < y2:
                nms_pool.append((score, x1, y1, x2, y2))

    if not by_cav:
        sys.exit(f"no rows found in {args.csv}")

    total_cavs = max(by_cav) + 1
    counts = [len(by_cav.get(c, [])) for c in range(total_cavs)]
    weights = [weight_of.get(c, 1.0) for c in range(total_cavs)]

    blob = np.zeros((total_cavs, WBF_MAX_QUERY_BOXES, 6), dtype="<f4")
    for c in range(total_cavs):
        boxes = by_cav.get(c, [])
        n = len(boxes)
        if n > WBF_MAX_QUERY_BOXES:
            print(f"  warning: cav{c} has {n} real boxes, "
                  f"clamping to WBF_MAX_QUERY_BOXES={WBF_MAX_QUERY_BOXES}")
            n = WBF_MAX_QUERY_BOXES
        for i in range(n):
            label, score, x1, y1, x2, y2 = boxes[i]
            blob[c, i] = (float(label), score, x1, y1, x2, y2)

    os.makedirs(out_dir, exist_ok=True)
    blob.tofile(os.path.join(out_dir, "wbf_boxes.bin"))

    with open(os.path.join(out_dir, "wbf_boxes.h"), "w") as f:
        f.write("/* GENERATED by gen_wbf_boxes.py -- do not edit.\n")
        f.write(f" *   {os.path.basename(args.csv)}: {total_cavs} CAVs, "
                f"counts {counts}\n")
        f.write(" */\n")
        f.write("#ifndef __WBF_BOXES_H__\n#define __WBF_BOXES_H__\n\n")
        f.write(f"#define WBF_REAL_TOTAL_CAVS {total_cavs}\n\n")
        vals = ", ".join(str(n) for n in counts)
        # section(".noncache"): wbf_stage's DMA engine reads this array as
        # counts_base_addr, and the CPU also touches it directly (main.cpp
        # passes wbf_real_box_count into wbf_stage_fire, and the O3 CPU's
        # speculation/prefetcher can walk up from that hot pointer) -- the
        # same DMA-read/CPU-cached collision that requires iou_real_box_
        # count to live here too (see iou_boxes.h's file header for the
        # full snoop-filter bug explanation).
        f.write(f"static int wbf_real_box_count[{total_cavs}] "
                "__attribute__((aligned(64), section(\".noncache\"))) = "
                f"{{ {vals} }};\n\n")
        wvals = ", ".join(f"{w:.6f}f" for w in weights)
        f.write(f"static const float wbf_real_weight[{total_cavs}] = "
                f"{{ {wvals} }};\n\n")
        f.write("/* [WBF_REAL_TOTAL_CAVS][WBF_MAX_QUERY_BOXES][6] float32, "
                "row [label, score, x1, y1, x2, y2] */\n")
        f.write("extern const float wbf_real_boxes[];\n\n")
        f.write("#endif\n")

    with open(os.path.join(out_dir, "wbf_boxes.S"), "w") as f:
        f.write("/* GENERATED by gen_wbf_boxes.py -- do not edit. */\n")
        f.write("\t.section .data\n")
        f.write("\t.balign 64\n")
        f.write("\t.global wbf_real_boxes\nwbf_real_boxes:\n")
        f.write('\t.incbin "wbf_boxes.bin"\n')

    # NMS: real per-round comparison counts, precomputed here (see file
    # header) from the same pooled real boxes just parsed above.
    nms_rounds = nms_real_rounds(nms_pool, args.nms_iou_thresh)
    nms_kept = len(nms_rounds) + (1 if nms_pool else 0)

    with open(os.path.join(out_dir, "nms_real_rounds.h"), "w") as f:
        f.write("/* GENERATED by gen_wbf_boxes.py -- do not edit.\n")
        f.write(f" *   {os.path.basename(args.csv)}: {len(nms_pool)} boxes "
                f"pooled, {nms_kept} kept\n")
        f.write(" */\n")
        f.write("#ifndef __NMS_REAL_ROUNDS_H__\n#define __NMS_REAL_ROUNDS_H__\n\n")
        f.write(f"#define NMS_REAL_NUM_ROUNDS {len(nms_rounds)}\n")
        f.write(f"#define NMS_REAL_TOTAL_BOXES {len(nms_pool)}\n")
        f.write(f"#define NMS_REAL_KEPT {nms_kept}\n\n")
        n = max(len(nms_rounds), 1)
        rvals = ", ".join(str(r) for r in nms_rounds) or "0"
        f.write(f"static const int nms_real_round_comparisons[{n}] = "
                f"{{ {rvals} }};\n")
        f.write("\n#endif\n")

    mb = blob.nbytes / 1e6
    print(f"{total_cavs} CAVs, real counts {counts}, weights {weights}, "
          f"{mb:.2f} MB embedded (padded to {WBF_MAX_QUERY_BOXES} boxes/CAV)")
    print(f"NMS: {len(nms_pool)} boxes pooled, {nms_kept} kept, "
          f"real total comparisons={sum(nms_rounds)}")


if __name__ == "__main__":
    main()
