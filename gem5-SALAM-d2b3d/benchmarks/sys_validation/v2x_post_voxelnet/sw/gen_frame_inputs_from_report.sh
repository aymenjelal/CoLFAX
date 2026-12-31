#!/bin/bash
# gen_frame_inputs_from_report.sh -- read cav_frame_report.csv (sections
# headed "CavN", each followed by a list of real frame IDs that have
# exactly N CAVs) and, for every listed frame, generate a standalone
# frames_input.bin/frames.h/frames.S via gen_frames.py -- one real frame
# per output, stored at:
#
#   framesets/cav<N>/frame_inputs/f<ID>/{frames_input.bin,frames.h,frames.S}
#
# This does NOT touch framesets/cav<N>/frames.* (the single frame already
# staged there) -- it builds a separate library of many real single-frame
# options per CAV count, to pick from or sweep over later.
#
# cav_frame_report.csv has CRLF line endings and unpadded frame IDs (e.g.
# "269"); gen_frames.py matches cache filenames exactly, which are 6-digit
# zero-padded (f000269_c488_rm.bin) -- ids are zero-padded here to match.
#
# Usage:
#   ./gen_frame_inputs_from_report.sh [--report FILE] [--cache-dir DIR]
#       [--out-base DIR | --storage-dir DIR] [--cavs 2,3,4] [--limit N]
#
#   --report FILE      default: ../../../../cav_frame_report.csv (repo root)
#   --cache-dir DIR    default: /home/ahmedaj/V2X/opencood_cpp_delta_compare/trt_cache
#   --out-base DIR     generate directly under DIR/cav<N>/frame_inputs/
#                       (default: framesets, i.e. in-place -- relative to
#                       this script's dir). Mutually exclusive with
#                       --storage-dir.
#   --storage-dir DIR  generate under DIR/cav<N>/frame_inputs/ (e.g. a
#                       larger disk/volume than the repo lives on), then
#                       symlink framesets/cav<N>/frame_inputs -> that path
#                       for every CAV count processed. Refuses to clobber
#                       an existing REAL (non-symlink) framesets/cav<N>/
#                       frame_inputs directory -- remove or move it first
#                       if you want to switch an already-populated CAV
#                       count over to external storage.
#   --cavs LIST        comma-separated CAV counts to process (default: all
#                       CavN sections found, 2..16)
#   --limit N          only process the first N frame IDs per CAV count
#                       (default: no limit -- see the storage warning below
#                       before running without one)
set -u

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPORT="$SCRIPT_DIR/../../../../cav_frame_report_final.csv"
CACHE_DIR="/home/kidus/I2V/trt_cache"
OUT_BASE="$SCRIPT_DIR/framesets"
STORAGE_DIR=""
CAVS_FILTER=""
LIMIT=0

while [ $# -gt 0 ]; do
    case "$1" in
        --report) REPORT="$2"; shift 2 ;;
        --cache-dir) CACHE_DIR="$2"; shift 2 ;;
        --out-base) OUT_BASE="$2"; shift 2 ;;
        --storage-dir) STORAGE_DIR="$2"; shift 2 ;;
        --cavs) CAVS_FILTER="$2"; shift 2 ;;
        --limit) LIMIT="$2"; shift 2 ;;
        *) echo "unknown arg: $1" >&2; exit 1 ;;
    esac
done

if [ -n "$STORAGE_DIR" ]; then
    OUT_BASE="$STORAGE_DIR"
fi

if [ ! -f "$REPORT" ]; then
    echo "report not found: $REPORT" >&2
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

# Point framesets/cav$1/frame_inputs at $STORAGE_DIR/cav$1/frame_inputs.
# Idempotent (ln -sfn), but refuses to touch a real (non-symlink)
# directory that's already there.
link_storage() {
    local n="$1"
    local link="$SCRIPT_DIR/framesets/cav$n/frame_inputs"
    local target="$STORAGE_DIR/cav$n/frame_inputs"
    mkdir -p "$target"
    if [ -e "$link" ] && [ ! -L "$link" ]; then
        echo "cav$n: framesets/cav$n/frame_inputs already exists as a" \
             "real directory, not a symlink -- leaving it alone" >&2
        return 1
    fi
    ln -sfn "$target" "$link"
}

total_ok=0
total_fail=0
current_n=""
frame_idx=0

while IFS= read -r line || [ -n "$line" ]; do
    line="${line%$'\r'}"   # strip CRLF
    [ -z "$line" ] && continue

    if [[ "$line" =~ ^Cav([0-9]+)$ ]]; then
        current_n="${BASH_REMATCH[1]}"
        frame_idx=0
        if [ ! -d "$SCRIPT_DIR/framesets/cav$current_n" ]; then
            # No existing frameset for this CAV count (e.g. Cav1 -- the
            # report's section for it is always empty) -- frame_inputs is
            # meant to live inside an already-established frameset dir,
            # not create a brand new top-level one.
            current_n=""
        elif [ -n "$STORAGE_DIR" ] && should_process "$current_n"; then
            link_storage "$current_n" || current_n=""   # skip this section on failure
        fi
        continue
    fi

    [ -z "$current_n" ] && continue
    should_process "$current_n" || continue
    [ "$LIMIT" -gt 0 ] && [ "$frame_idx" -ge "$LIMIT" ] && continue

    fid_raw="$line"
    fid_padded=$(printf "%06d" "$fid_raw")
    frame_idx=$((frame_idx + 1))

    out_dir="$OUT_BASE/cav$current_n/frame_inputs/f$fid_padded"
    if [ -f "$out_dir/frames_input.bin" ]; then
        echo "cav$current_n f$fid_padded: already exists, skipping"
        total_ok=$((total_ok + 1))
        continue
    fi

    mkdir -p "$out_dir"

    # Cap to exactly $current_n real CAVs when the cache has more than
    # that for this frame -- gen_frames.py takes every CAV file present
    # for a frame id with no concept of "give me exactly N", so a frame
    # whose real capture happens to have more real CAVs than this folder's
    # nominal count would otherwise produce frames.h's TOTAL_CAVS (raw)
    # far exceeding the folder's real/filtered CAV count (confirmed: one
    # frame filed under "Cav8" had 16 real CAVs in the cache, nearly
    # doubling delta+masking's simulated cost for no real reason). Mirrors
    # gen_synthetic_framesets.py's own trick -- stage an exact CAV subset
    # into a temp dir and hand that to the unmodified gen_frames.py -- just
    # capping down to N instead of padding up to N with synthetic CAVs.
    # Safe to pick *any* N of the available real CAVs: delta_to_boxes3d
    # never reads real tensor values (FixedLatencyUnit, timing-only), so
    # which specific CAVs are chosen has zero effect on any measured time,
    # only the COUNT does.
    real_cavs=($(ls "$CACHE_DIR"/f${fid_padded}_c*_rm.bin 2>/dev/null | \
                 sed -E "s#.*f${fid_padded}_c([0-9]+)_rm\.bin#\1#" | sort -n))
    if [ "${#real_cavs[@]}" -lt "$current_n" ]; then
        echo "cav$current_n f$fid_padded: FAILED (only ${#real_cavs[@]} real CAVs in cache, need $current_n)"
        total_fail=$((total_fail + 1))
        continue
    fi

    gen_cache_dir="$CACHE_DIR"
    stage_dir=""
    if [ "${#real_cavs[@]}" -gt "$current_n" ]; then
        stage_dir=$(mktemp -d)
        for i in $(seq 0 $((current_n - 1))); do
            cav="${real_cavs[$i]}"
            ln -s "$CACHE_DIR/f${fid_padded}_c${cav}_rm.bin"  "$stage_dir/"
            ln -s "$CACHE_DIR/f${fid_padded}_c${cav}_psm.bin" "$stage_dir/"
        done
        gen_cache_dir="$stage_dir"
    fi

    if python3 "$SCRIPT_DIR/gen_frames.py" --cache-dir "$gen_cache_dir" \
            --frames "f$fid_padded" --out-dir "$out_dir" \
            > "$out_dir/gen.log" 2>&1; then
        echo "cav$current_n f$fid_padded: ok"
        total_ok=$((total_ok + 1))
    else
        echo "cav$current_n f$fid_padded: FAILED (see $out_dir/gen.log)"
        total_fail=$((total_fail + 1))
    fi
    [ -n "$stage_dir" ] && rm -rf "$stage_dir"
done < "$REPORT"

echo
echo "=============== SUMMARY ==============="
echo "ok:     $total_ok"
echo "failed: $total_fail"
