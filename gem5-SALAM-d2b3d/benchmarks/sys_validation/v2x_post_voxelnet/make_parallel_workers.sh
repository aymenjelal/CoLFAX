#!/bin/bash
# make_parallel_workers.sh -- create one fully isolated copy of this whole
# benchmark directory per CAV count, so run_frame_sweep.sh can be run
# simultaneously in several terminals (one per CAV count) without them
# corrupting each other. Same idea as v2x_post_kidus's own
# make_parallel_workers.sh, adapted for this benchmark's layout.
#
# Why a naive parallel run breaks: every run_system.sh -b invocation:
#   - runs `make all` (== `clean` then `build`) IN PLACE inside sw/ and hw/
#     -- two workers sharing one sw/ would have one worker's `clean` wipe
#     the object files the other worker's `build` just produced.
#   - regenerates configs/SALAM/fs_$BENCH.py and configs/SALAM/$BENCH.py --
#     these live in a directory SHARED across every benchmark, keyed only by
#     --bench name (not --bench-path), so two workers using the same --bench
#     would overwrite each other's generated system config mid-run even
#     though their sw/ dirs were otherwise separate.
#   - writes stats.txt etc. under BM_ARM_OUT/$BENCH_PATH -- already isolated
#     as long as BENCH_PATH differs, which a directory copy gives for free.
#
# So each worker needs BOTH its own directory (isolates sw/, hw/, BM_ARM_OUT)
# AND its own --bench name (isolates configs/SALAM/fs_$BENCH.py). This script
# gives both by naming the copy identically to the bench name it bakes into
# that copy's run_frame_sweep.sh (v2x_post_voxelnet_cav<N> for both).
#
# sw/framesets/cav<N>/frame_inputs is already a per-CAV-count symlink to the
# real VoxelNet frame data on /z (tens of GB total, read-only from
# run_frame_sweep.sh's perspective) -- cp -a preserves those symlinks as
# symlinks rather than dereferencing them, so copying this whole directory
# per worker is cheap and every worker still shares the one canonical /z
# tree. Stale per-run artifacts (sweep_report_cav_*.csv,
# last_frame_sweep_run.log) are excluded -- dead weight a fresh worker
# doesn't need.
#
# Usage:
#   ./make_parallel_workers.sh [--cavs 2,3,4,5,6,7] [--base-dir DIR]
#
#   --cavs LIST     comma-separated CAV counts to create workers for
#                    (default: 2-14, the full range this benchmark has
#                    VoxelNet frame data for)
#   --base-dir DIR  where to create worker copies (default: this script's
#                    parent dir, i.e. benchmarks/sys_validation/ -- workers
#                    end up as siblings of this benchmark, matching its own
#                    nesting depth from the repo root)
set -u

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
BENCH_NAME="$(basename "$SCRIPT_DIR")"          # v2x_post_voxelnet
BASE_DIR="$(dirname "$SCRIPT_DIR")"             # .../sys_validation
CAVS_LIST="2,3,4,5,6,7,8,9,10,11,12,13,14"

while [ $# -gt 0 ]; do
    case "$1" in
        --cavs) CAVS_LIST="$2"; shift 2 ;;
        --base-dir) BASE_DIR="$2"; shift 2 ;;
        *) echo "unknown arg: $1" >&2; exit 1 ;;
    esac
done

if [ ! -d "$SCRIPT_DIR/sw/framesets" ]; then
    echo "sw/framesets not found -- aborting" >&2
    exit 1
fi

IFS=',' read -ra CAVS <<< "$CAVS_LIST"
for n in "${CAVS[@]}"; do
    worker_name="${BENCH_NAME}_cav${n}"
    worker_dir="$BASE_DIR/$worker_name"

    if [ -e "$worker_dir" ]; then
        echo "$worker_name: $worker_dir already exists -- skipping (remove it first to rebuild)"
        continue
    fi

    if [ ! -d "$SCRIPT_DIR/sw/framesets/cav$n" ]; then
        echo "$worker_name: no sw/framesets/cav$n -- skipping (no VoxelNet data for this CAV count)"
        continue
    fi

    echo "$worker_name: creating $worker_dir ..."
    # cp -a, not rsync (not guaranteed present in the container image):
    # preserves the per-cav frame_inputs symlinks as symlinks rather than
    # dereferencing them, so this never duplicates the real /z data.
    cp -a "$SCRIPT_DIR" "$worker_dir"
    rm -f "$worker_dir"/sweep_report_cav_*.csv
    rm -f "$worker_dir/last_frame_sweep_run.log"

    # Bake this worker's own BENCH/BENCH_PATH into its copy of
    # run_frame_sweep.sh -- both set to worker_name, so BENCH_PATH is
    # exactly where this copy actually lives (relative to the repo root)
    # and BENCH picks a configs/SALAM/fs_$BENCH.py slot no other worker
    # (or the original) uses.
    sed -i \
        -e "s#^BENCH=\"\${BENCH:-v2x_post_voxelnet}\"#BENCH=\"\${BENCH:-$worker_name}\"#" \
        -e "s#^BENCH_PATH=\"\${BENCH_PATH:-benchmarks/sys_validation/v2x_post_voxelnet}\"#BENCH_PATH=\"\${BENCH_PATH:-benchmarks/sys_validation/$worker_name}\"#" \
        "$worker_dir/run_frame_sweep.sh"

    echo "$worker_name: ready -- run with:"
    echo "  bash $worker_dir/run_frame_sweep.sh --cavs $n"
done

echo
echo "=============== DONE ==============="
echo "Each worker only needs its own single CAV count -- pass --cavs N when"
echo "invoking it (its sw/framesets dir still has every cav<N> subdir, so"
echo "omitting --cavs would redundantly re-run every OTHER worker's CAV"
echo "count too)."
