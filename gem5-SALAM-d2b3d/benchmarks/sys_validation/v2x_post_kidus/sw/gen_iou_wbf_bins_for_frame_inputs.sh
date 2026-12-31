#!/bin/bash
# gen_iou_wbf_bins_for_frame_inputs.sh -- run gen_iou_boxes.py/
# gen_wbf_boxes.py over every per-frame CSV pair that move_frame_dumps.sh
# staged into framesets/cav<N>/frame_inputs/f<ID>/, producing the linkable
# blobs (iou_boxes.bin/.h/.S, wbf_boxes.bin/.h/.S) right alongside them --
# same convention as framesets/cav<N>/'s own top-level iou_boxes_N.csv ->
# iou_boxes.bin/.h/.S.
#
# Per frame folder:
#   iou_boxes.csv             -> iou_boxes.bin/.h/.S
#   wbf_prefiltered_boxes.csv -> wbf_boxes.bin/.h/.S
#
# Idempotent: skips a generator if its .bin already exists in that folder,
# so this is safe to re-run/resume (e.g. after adding more frames via
# move_frame_dumps.sh).
#
# Usage:
#   ./gen_iou_wbf_bins_for_frame_inputs.sh [--base DIR] [--cavs 2,3,4]
#
#   --base DIR   default: framesets (relative to this script's dir)
#   --cavs LIST  comma-separated CAV counts to process (default: all
#                cav<N>/frame_inputs dirs found under --base)
set -u

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
BASE="$SCRIPT_DIR/framesets"
CAVS_FILTER=""

while [ $# -gt 0 ]; do
    case "$1" in
        --base) BASE="$2"; shift 2 ;;
        --cavs) CAVS_FILTER="$2"; shift 2 ;;
        *) echo "unknown arg: $1" >&2; exit 1 ;;
    esac
done

should_process() {
    [ -z "$CAVS_FILTER" ] && return 0
    case ",$CAVS_FILTER," in *",$1,"*) return 0 ;; esac
    return 1
}

iou_ok=0; iou_skip=0; iou_fail=0; iou_missing=0
wbf_ok=0; wbf_skip=0; wbf_fail=0; wbf_missing=0

for cav_dir in "$BASE"/cav*/; do
    [ -d "$cav_dir" ] || continue
    n="$(basename "$cav_dir" | sed 's/^cav//')"
    should_process "$n" || continue
    [ -d "$cav_dir/frame_inputs" ] || continue

    frame_count=0
    for frame_dir in "$cav_dir"frame_inputs/f*/; do
        [ -d "$frame_dir" ] || continue
        frame_dir="${frame_dir%/}"

        if [ -f "$frame_dir/iou_boxes.csv" ]; then
            if [ -f "$frame_dir/iou_boxes.bin" ]; then
                iou_skip=$((iou_skip + 1))
            elif python3 "$SCRIPT_DIR/gen_iou_boxes.py" \
                    --csv "$frame_dir/iou_boxes.csv" --out-dir "$frame_dir" \
                    > "$frame_dir/gen_iou.log" 2>&1; then
                iou_ok=$((iou_ok + 1))
            else
                echo "$(basename "$cav_dir")/$(basename "$frame_dir"): iou FAILED (see gen_iou.log)"
                iou_fail=$((iou_fail + 1))
            fi
        else
            iou_missing=$((iou_missing + 1))
        fi

        if [ -f "$frame_dir/wbf_prefiltered_boxes.csv" ]; then
            if [ -f "$frame_dir/wbf_boxes.bin" ]; then
                wbf_skip=$((wbf_skip + 1))
            elif python3 "$SCRIPT_DIR/gen_wbf_boxes.py" \
                    --csv "$frame_dir/wbf_prefiltered_boxes.csv" --out-dir "$frame_dir" \
                    > "$frame_dir/gen_wbf.log" 2>&1; then
                wbf_ok=$((wbf_ok + 1))
            else
                echo "$(basename "$cav_dir")/$(basename "$frame_dir"): wbf FAILED (see gen_wbf.log)"
                wbf_fail=$((wbf_fail + 1))
            fi
        else
            wbf_missing=$((wbf_missing + 1))
        fi

        frame_count=$((frame_count + 1))
        if [ $((frame_count % 100)) -eq 0 ]; then
            echo "cav$n: $frame_count frames processed..."
        fi
    done
    echo "cav$n: done ($frame_count frames)"
done

echo
echo "=============== SUMMARY ==============="
echo "iou: ok=$iou_ok skipped=$iou_skip failed=$iou_fail missing_csv=$iou_missing"
echo "wbf: ok=$wbf_ok skipped=$wbf_skip failed=$wbf_fail missing_csv=$wbf_missing"
