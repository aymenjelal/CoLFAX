#!/bin/bash
# gen_frame_inputs_from_controlled_dump.sh -- build/refresh frame_inputs for
# frame_dumps_controlled's frames (currently: 1552-1979, cav2-7), using
#
#   frame_dumps_controlled/<frameID>/cav<N>/{iou_boxes.csv,wbf_prefiltered_boxes.csv}
#
# as the authoritative per-frame source. This is an INVERTED layout from the
# older frame_dumps/cav<N>/<frameID>/ the report-driven pipeline (gen_frame_
# inputs_from_report.sh + move_frame_dumps.sh) used -- frame_dumps_controlled
# enumerates its own (frameID, CAV count) pairs directly by directory
# structure, so this script walks that instead of cav_frame_report_final.csv
# (whose Cav2-6 sections don't even cover this frame range; only Cav7's
# section happens to coincide with it exactly).
#
# Per (frameID, N) pair found under --src:
#   1. frames_input.bin/.h/.S -- generated via gen_frames.py from the raw
#      TensorRT cache (same cap-down-to-N logic as gen_frame_inputs_from_
#      report.sh: if the cache has more than N real CAVs for this frame,
#      stage exactly N of them into a temp dir first). Skipped if it already
#      exists -- delta+masking's synthetic input is independent of which
#      iou/wbf source is used, so e.g. cav7's frames_input.bin (already
#      built from the old dump) is left untouched.
#   2. iou_boxes.csv / wbf_prefiltered_boxes.csv -- copied from
#      frame_dumps_controlled, UNCONDITIONALLY OVERWRITING any existing
#      copy. This is the authoritative refresh this script exists for.
#   3. Any stale iou_boxes.bin/.h/.S, wbf_boxes.bin/.h/.S, nms_real_rounds.h,
#      gen_iou.log, gen_wbf.log are deleted so gen_iou_wbf_bins_for_frame_
#      inputs.sh (idempotent -- skips a generator if its .bin already
#      exists) regenerates them fresh from the refreshed CSVs instead of
#      silently keeping stale binaries built from the old CSVs. Run that
#      script yourself afterward -- this one only stages inputs.
#
# Usage:
#   ./gen_frame_inputs_from_controlled_dump.sh [--src DIR] [--cache-dir DIR]
#       [--cavs 2,3,4,5,6,7]
#
#   --src DIR        default: ../../../../frame_dumps_controlled (repo root)
#   --cache-dir DIR  default: /home/kidus/I2V/trt_cache
#   --cavs LIST      comma-separated CAV counts to process (default: all
#                     cav<N> dirs found under each frame's --src entry)
set -u

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
SRC="$SCRIPT_DIR/../../../../frame_dumps_controlled"
CACHE_DIR="/home/kidus/I2V/trt_cache"
OUT_BASE="$SCRIPT_DIR/framesets"
CAVS_FILTER=""

while [ $# -gt 0 ]; do
    case "$1" in
        --src) SRC="$2"; shift 2 ;;
        --cache-dir) CACHE_DIR="$2"; shift 2 ;;
        --cavs) CAVS_FILTER="$2"; shift 2 ;;
        *) echo "unknown arg: $1" >&2; exit 1 ;;
    esac
done

if [ ! -d "$SRC" ]; then
    echo "source dir not found: $SRC" >&2
    exit 1
fi
if [ ! -d "$CACHE_DIR" ]; then
    echo "cache dir not found: $CACHE_DIR" >&2
    exit 1
fi

should_process() {
    [ -z "$CAVS_FILTER" ] && return 0
    case ",$CAVS_FILTER," in *",$1,"*) return 0 ;; esac
    return 1
}

frames_ok=0; frames_skip=0; frames_fail=0
csv_ok=0
pair_count=0

for frame_dir in "$SRC"/*/; do
    [ -d "$frame_dir" ] || continue
    fid_raw="$(basename "$frame_dir")"
    [[ "$fid_raw" =~ ^[0-9]+$ ]] || continue
    fid_padded=$(printf "%06d" "$fid_raw")

    for cav_dir in "$frame_dir"cav*/; do
        [ -d "$cav_dir" ] || continue
        n="$(basename "$cav_dir" | sed 's/^cav//')"
        should_process "$n" || continue

        if [ ! -d "$OUT_BASE/cav$n" ]; then
            echo "cav$n: no framesets/cav$n -- skipping f$fid_padded" >&2
            continue
        fi

        out_dir="$OUT_BASE/cav$n/frame_inputs/f$fid_padded"
        mkdir -p "$out_dir"

        # --- 1. frames_input.bin/.h/.S -- ALWAYS regenerated, even if a
        # frames_input.bin is already there: an existing one is stale here
        # (built from the previous controlled dump and/or a pre-998
        # trt_cache), so delete it first and rebuild from the current cache.
        rm -f "$out_dir/frames_input.bin" "$out_dir/frames.h" \
              "$out_dir/frames.S" "$out_dir/gen.log"
        real_cavs=($(ls "$CACHE_DIR"/f${fid_padded}_c*_rm.bin 2>/dev/null | \
                     sed -E "s#.*f${fid_padded}_c([0-9]+)_rm\.bin#\1#" | sort -n))
        if [ "${#real_cavs[@]}" -lt "$n" ]; then
            echo "cav$n f$fid_padded: FAILED (only ${#real_cavs[@]} real CAVs in cache, need $n)"
            frames_fail=$((frames_fail + 1))
        else
            gen_cache_dir="$CACHE_DIR"
            stage_dir=""
            if [ "${#real_cavs[@]}" -gt "$n" ]; then
                stage_dir=$(mktemp -d)
                for i in $(seq 0 $((n - 1))); do
                    cav="${real_cavs[$i]}"
                    ln -s "$CACHE_DIR/f${fid_padded}_c${cav}_rm.bin"  "$stage_dir/"
                    ln -s "$CACHE_DIR/f${fid_padded}_c${cav}_psm.bin" "$stage_dir/"
                done
                gen_cache_dir="$stage_dir"
            fi

            if python3 "$SCRIPT_DIR/gen_frames.py" --cache-dir "$gen_cache_dir" \
                    --frames "f$fid_padded" --out-dir "$out_dir" \
                    > "$out_dir/gen.log" 2>&1; then
                frames_ok=$((frames_ok + 1))
            else
                echo "cav$n f$fid_padded: FAILED (see $out_dir/gen.log)"
                frames_fail=$((frames_fail + 1))
            fi
            [ -n "$stage_dir" ] && rm -rf "$stage_dir"
        fi

        # --- 2. iou_boxes.csv / wbf_prefiltered_boxes.csv: unconditional overwrite ---
        cp "$cav_dir"iou_boxes.csv "$out_dir/iou_boxes.csv"
        cp "$cav_dir"wbf_prefiltered_boxes.csv "$out_dir/wbf_prefiltered_boxes.csv"
        csv_ok=$((csv_ok + 1))

        # --- 3. drop stale derived files so the bin-gen script rebuilds them ---
        rm -f "$out_dir"/iou_boxes.bin "$out_dir"/iou_boxes.h "$out_dir"/iou_boxes.S \
              "$out_dir"/wbf_boxes.bin "$out_dir"/wbf_boxes.h "$out_dir"/wbf_boxes.S \
              "$out_dir"/nms_real_rounds.h "$out_dir"/gen_iou.log "$out_dir"/gen_wbf.log

        pair_count=$((pair_count + 1))
        if [ $((pair_count % 200)) -eq 0 ]; then
            echo "$pair_count (frame,cav) pairs staged..."
        fi
    done
done

echo
echo "=============== SUMMARY ==============="
echo "frames_input: ok=$frames_ok failed=$frames_fail"
echo "csv staged (overwritten): $csv_ok"
echo
echo "Next: ./gen_iou_wbf_bins_for_frame_inputs.sh --cavs ${CAVS_FILTER:-2,3,4,5,6,7,8,9,10,11,12,13,14,15,16}" \
     "to regenerate the .bin/.h/.S + nms_real_rounds.h from the refreshed CSVs."
