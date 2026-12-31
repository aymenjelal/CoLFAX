#!/bin/bash
# CAV-count sweep: one gem5 run per frameset (2..7 CAVs from the real
# dataset, one frame each, plus 8..16 CAVs synthesized on top of a real
# frame), so the accelerator's end-of-run "Runtime:" line is that frame's
# total.
#
# Framesets 2..7 are pre-generated on the HOST with:
#   python3 sw/gen_frames.py --cache-dir <trt_cache> --frames <fid> \
#       --out-dir sw/framesets/cav<N>
#
# Framesets 8..16 (beyond the real dataset's max of 7 CAVs/frame) are
# generated with:
#   python3 sw/gen_synthetic_framesets.py --cache-dir <synthetic_trt_cache> \
#       --frame-id <fid> --counts 8,9,10,11,12,13,14,15,16 \
#       --out-base sw/framesets
#
# Usage (from the gem5-SALAM repo root, inside the docker container):
#   bash benchmarks/sys_validation/v2x_post_kidus/run_cav_sweep.sh
set -e

BENCH=v2x_post
BENCH_PATH=benchmarks/sys_validation/v2x_post_kidus
SW=$BENCH_PATH/sw
OUT=BM_ARM_OUT/$BENCH_PATH
RES=$BENCH_PATH/cav_sweep_results

mkdir -p "$RES"

for n in 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16; do
    SET=$SW/framesets/cav$n
    if [ ! -f "$SET/frames_input.bin" ]; then
        echo "missing $SET -- generate framesets on the host first"; exit 1
    fi
    echo "==================== CAV count $n ===================="
    cp "$SET/frames_input.bin" "$SET/frames.h" "$SET/frames.S" "$SW/"
    cp "$SET/iou_boxes.bin" "$SET/iou_boxes.h" "$SET/iou_boxes.S" "$SW/"
    cp "$SET/wbf_boxes.bin" "$SET/wbf_boxes.h" "$SET/wbf_boxes.S" "$SW/"

    ./tools/run_system.sh --bench "$BENCH" --bench-path "$BENCH_PATH" \
        -f "CommInterface,NoncoherentDma" -b -p out

    cp "$OUT/debug-trace.txt"   "$RES/debug-trace.cav$n.txt"
    cp "$OUT/stats.txt"         "$RES/stats.cav$n.txt"    2>/dev/null || true
    cp "$OUT/system.terminal"   "$RES/terminal.cav$n.txt" 2>/dev/null || true
done

echo
echo "=============== CAV SWEEP SUMMARY ==============="
for n in 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16; do
    rt=$(grep "Runtime:.*cycles" "$RES/debug-trace.cav$n.txt" | awk '{sum += $2} END {if (NR) print sum}')
    last_rt=$(grep "Runtime:.*cycles" "$RES/debug-trace.cav$n.txt" | tail -1 | awk '{print $2}')
    invocations=$(grep -c "top.llvm_interface" "$RES/debug-trace.cav$n.txt" 2>/dev/null || true)
    complete=$(grep -q "m5_exit instruction encountered" "$RES/debug-trace.cav$n.txt" && echo yes || echo no)
    ss=$(grep -m1 "^simSeconds" "$RES/stats.cav$n.txt" 2>/dev/null | awk '{print $2}')
    echo "cav$n: total accel Runtime = ${rt:-?} cycles | last call = ${last_rt:-?} cycles | top invocations = ${invocations:-?}/$n | complete = $complete | frame simSeconds = ${ss:-?}"
done
