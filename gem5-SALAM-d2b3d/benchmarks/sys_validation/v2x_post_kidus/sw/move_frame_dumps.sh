#!/bin/bash
# move_frame_dumps.sh -- move real per-frame iou_boxes.csv/
# wbf_prefiltered_boxes.csv dumps from frame_dumps/cav<N>/<frameID>/ into
# their matching framesets/cav<N>/frame_inputs/f<paddedID>/ (the per-frame
# library gen_frame_inputs_from_report.sh builds frames_input.bin/frames.h
# into). Source layout (already organized by CAV count and frame ID):
#
#   frame_dumps/cav<N>/<frameID>/iou_boxes.csv
#   frame_dumps/cav<N>/<frameID>/wbf_prefiltered_boxes.csv
#
# matches gen_iou_boxes.py's (cav_index,xmin,ymin,xmax,ymax) and
# gen_wbf_boxes.py's (cav_index,label,score,weight,x1,y1,x2,y2) input
# schemas exactly -- filenames are kept as-is at the destination (no
# per-CAV-count suffix needed, since each destination folder is already
# one specific frame). frame_dumps/cav<N>/'s other top-level files
# (wbf_input_dump.csv, profile_*.csv, sweep.log) are NOT per-frame and are
# left untouched.
#
# Frame IDs in frame_dumps are unpadded (e.g. "1514"); destination folders
# use the same 6-digit zero-padded convention as gen_frame_inputs_from_
# report.sh (f001514), so this is safe to run before, during, or after
# that script -- the two converge on the same f<ID> folder regardless of
# which one creates it first.
#
# Usage:
#   ./move_frame_dumps.sh [--src DIR] [--dest-base DIR] [--cavs 2,3,4]
#
#   --src DIR        default: ../../../../frame_dumps (repo root)
#   --dest-base DIR  default: framesets (relative to this script's dir)
#   --cavs LIST      comma-separated CAV counts to process (default: all
#                     cav<N> dirs found under --src)
set -u

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
SRC="$SCRIPT_DIR/../../../../frame_dumps"
DEST_BASE="$SCRIPT_DIR/framesets"
CAVS_FILTER=""

while [ $# -gt 0 ]; do
    case "$1" in
        --src) SRC="$2"; shift 2 ;;
        --dest-base) DEST_BASE="$2"; shift 2 ;;
        --cavs) CAVS_FILTER="$2"; shift 2 ;;
        *) echo "unknown arg: $1" >&2; exit 1 ;;
    esac
done

if [ ! -d "$SRC" ]; then
    echo "source dir not found: $SRC" >&2
    exit 1
fi

should_process() {
    [ -z "$CAVS_FILTER" ] && return 0
    case ",$CAVS_FILTER," in *",$1,"*) return 0 ;; esac
    return 1
}

moved=0
skipped_existing=0
missing_files=0
skipped_no_frameset=0

for cav_dir in "$SRC"/cav*/; do
    [ -d "$cav_dir" ] || continue
    n="$(basename "$cav_dir" | sed 's/^cav//')"
    should_process "$n" || continue

    if [ ! -d "$DEST_BASE/cav$n" ]; then
        echo "cav$n: no framesets/cav$n -- skipping ($(find "$cav_dir" -mindepth 1 -maxdepth 1 -regex '.*/[0-9]+' | wc -l) frame dirs)" >&2
        skipped_no_frameset=$((skipped_no_frameset + 1))
        continue
    fi

    frame_count=0
    for frame_dir in "$cav_dir"*/; do
        [ -d "$frame_dir" ] || continue
        fid="$(basename "$frame_dir")"
        [[ "$fid" =~ ^[0-9]+$ ]] || continue   # skip non-numeric entries

        fid_padded=$(printf "%06d" "$fid")
        dest_dir="$DEST_BASE/cav$n/frame_inputs/f$fid_padded"
        mkdir -p "$dest_dir"

        for base in iou_boxes.csv wbf_prefiltered_boxes.csv; do
            src_file="$frame_dir$base"
            dest_file="$dest_dir/$base"
            [ -f "$src_file" ] || { missing_files=$((missing_files + 1)); continue; }
            if [ -f "$dest_file" ]; then
                skipped_existing=$((skipped_existing + 1))
                continue
            fi
            mv "$src_file" "$dest_file"
            moved=$((moved + 1))
        done

        frame_count=$((frame_count + 1))
        if [ $((frame_count % 100)) -eq 0 ]; then
            echo "cav$n: $frame_count frames processed..."
        fi
    done
    echo "cav$n: done ($frame_count frames)"
done

echo
echo "=============== SUMMARY ==============="
echo "files moved:              $moved"
echo "skipped (dest existed):   $skipped_existing"
echo "missing (source lacked):  $missing_files"
echo "cav counts w/o frameset:  $skipped_no_frameset"
