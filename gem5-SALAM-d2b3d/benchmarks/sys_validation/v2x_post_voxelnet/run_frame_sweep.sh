#!/bin/bash
# Per-frame timing sweep: for every CAV count N, run one gem5 build+sim per
# real frame found under sw/framesets/cav<N>/frame_inputs/f<ID>/ (each
# already has frames_input.bin/.h/.S, iou_boxes.bin/.h/.S, wbf_boxes.bin/.h/.S
# from gen_frame_inputs_from_report.sh + move_frame_dumps.sh +
# gen_iou_wbf_bins_for_frame_inputs.sh), and write one row per frame to
# sweep_report_cav_<N>.csv with the same 4-stage timing breakdown used
# throughout this benchmark (delta+masking, IoU peer-weight, WBF, NMS).
#
# Does NOT archive raw per-frame stats.txt/debug-trace.txt (unlike
# run_cav_sweep.sh) -- stats.txt alone can be 10-20+ MB, and there can be
# thousands of frames, so keeping them all would be enormous. Only the
# extracted timing numbers are kept, in the CSV.
#
# WARNING: this is a MUCH bigger sweep than run_cav_sweep.sh's 15 runs --
# every frame under every processed CAV count gets its own full gem5
# build+run cycle. With thousands of frames total, expect this to take
# hours (potentially much longer depending on host speed) if run
# unbounded. Use --limit / --cavs to test on a slice first.
#
# Usage (from the gem5-SALAM repo root, inside the docker container):
#   bash benchmarks/sys_validation/v2x_post_kidus/run_frame_sweep.sh \
#       [--cavs 2,3,4] [--limit N] [--timeout SECONDS]
#
#   --cavs LIST     comma-separated CAV counts to process (default: all
#                    cav<N>/frame_inputs dirs found)
#   --limit N        only process the first N frames per CAV count
#                    (default: no limit)
#   --timeout SECS   kill and skip any single frame's build+run if it
#                    takes longer than this (default: 300) -- protects the
#                    whole sweep from one hung/pathological frame blocking
#                    everything indefinitely (the exact failure mode a
#                    couple of real bugs this session actually hit).
set -u

# BENCH/BENCH_PATH are overridable via env var (default: the original single
# in-place location) so a directory COPY of this whole benchmark -- e.g.
# v2x_post_kidus_cav5, for running several CAV counts in parallel without
# every copy colliding on the same sw/ build dir, BM_ARM_OUT subtree, and
# shared configs/SALAM/fs_$BENCH.py -- just needs its own copy's
# run_frame_sweep.sh to set these two differently. See
# make_parallel_workers.sh, which does exactly that per copy.
BENCH="${BENCH:-v2x_post_voxelnet}"
BENCH_PATH="${BENCH_PATH:-benchmarks/sys_validation/v2x_post_voxelnet}"
SW=$BENCH_PATH/sw
OUT=BM_ARM_OUT/$BENCH_PATH
CAVS_FILTER=""
LIMIT=0
TIMEOUT_SECS=300

while [ $# -gt 0 ]; do
    case "$1" in
        --cavs) CAVS_FILTER="$2"; shift 2 ;;
        --limit) LIMIT="$2"; shift 2 ;;
        --timeout) TIMEOUT_SECS="$2"; shift 2 ;;
        *) echo "unknown arg: $1" >&2; exit 1 ;;
    esac
done

should_process() {
    [ -z "$CAVS_FILTER" ] && return 0
    case ",$CAVS_FILTER," in *",$1,"*) return 0 ;; esac
    return 1
}

# Ctrl+C (or any kill of this script) must take the WHOLE in-flight
# build/run with it -- timeout -> run_system.sh -> make/gem5.opt is several
# layers deep, and a plain SIGINT to this script alone doesn't reliably
# propagate through all of them (confirmed: gem5.opt survived as an orphan
# after Ctrl+C once). Each frame's run is launched via `setsid ... &`,
# which makes it the leader of its own new process group (PGID == its own
# PID); on interrupt we kill that whole group with `kill -- -PGID`, taking
# out timeout/run_system.sh/make/gem5.opt in one shot regardless of nesting.
RUN_PID=""
cleanup() {
    echo
    if [ -n "$RUN_PID" ] && kill -0 "$RUN_PID" 2>/dev/null; then
        echo "Interrupted -- killing in-flight build/run (process group $RUN_PID)..."
        kill -TERM -- "-$RUN_PID" 2>/dev/null
        sleep 2
        kill -KILL -- "-$RUN_PID" 2>/dev/null
    fi
    exit 130
}
trap cleanup INT TERM

for n in 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16; do
    should_process "$n" || continue

    FI="$SW/framesets/cav$n/frame_inputs"
    if [ ! -d "$FI" ]; then
        echo "cav$n: no frame_inputs dir, skipping"
        continue
    fi

    csv="$BENCH_PATH/sweep_report_cav_$n.csv"
    echo "FrameNumber,DeltaMasking_us,IoUPeerWeight_us,WBF_us,NMS_us,Total_us,Status" > "$csv"

    echo "==================== CAV count $n ===================="
    frame_idx=0
    for frame_dir in "$FI"/f*/; do
        [ -d "$frame_dir" ] || continue
        [ "$LIMIT" -gt 0 ] && [ "$frame_idx" -ge "$LIMIT" ] && break
        frame_idx=$((frame_idx + 1))

        fid_padded="$(basename "$frame_dir" | sed 's/^f//')"
        fid_num=$((10#$fid_padded))

        missing=0
        for base in frames_input.bin frames.h frames.S \
                    iou_boxes.bin iou_boxes.h iou_boxes.S \
                    wbf_boxes.bin wbf_boxes.h wbf_boxes.S \
                    nms_real_rounds.h; do
            [ -f "$frame_dir$base" ] || missing=1
        done
        if [ "$missing" -eq 1 ]; then
            echo "$fid_num,,,,,,MISSING_INPUTS" >> "$csv"
            continue
        fi

        cp "$frame_dir"frames_input.bin "$frame_dir"frames.h "$frame_dir"frames.S "$SW/"
        cp "$frame_dir"iou_boxes.bin "$frame_dir"iou_boxes.h "$frame_dir"iou_boxes.S "$SW/"
        cp "$frame_dir"wbf_boxes.bin "$frame_dir"wbf_boxes.h "$frame_dir"wbf_boxes.S "$SW/"
        cp "$frame_dir"nms_real_rounds.h "$SW/"

        run_log="$BENCH_PATH/last_frame_sweep_run.log"
        setsid timeout "$TIMEOUT_SECS" ./tools/run_system.sh --bench "$BENCH" \
                --bench-path "$BENCH_PATH" -f "CommInterface,NoncoherentDma" \
                -b -p out > "$run_log" 2>&1 &
        RUN_PID=$!
        wait "$RUN_PID"
        run_rc=$?
        RUN_PID=""
        if [ "$run_rc" -ne 0 ]; then
            status="TIMEOUT_OR_BUILD_FAIL"
            echo "$fid_num,,,,,,$status" >> "$csv"
            echo "  f$fid_padded: $status (see $run_log)"
            continue
        fi

        # simTicks (exact integer ticks), not simSeconds -- gem5 rounds
        # simSeconds to 6 decimal places in SECONDS, which is already only
        # whole-microsecond precision (0.000287 = 287.000000us, no
        # sub-us digits survive). simTicks is exact; at this config's
        # simFreq=1e12 ticks/sec, us = ticks/1e6 with no precision loss.
        # 4 stage dumps expected (delta+masking, IoU, WBF, NMS) -- a 5th
        # simTicks block sometimes follows (gem5's automatic dump at
        # m5_exit(), capturing whatever accumulated since NMS's own
        # m5_dump_stats()); that trailing block isn't a named stage and is
        # intentionally not read here.
        ticks=($(grep "^simTicks" "$OUT/stats.txt" 2>/dev/null | awk '{print $2}'))
        if [ "${#ticks[@]}" -lt 4 ]; then
            echo "$fid_num,,,,,,INCOMPLETE_STATS" >> "$csv"
            echo "  f$fid_padded: INCOMPLETE_STATS"
            continue
        fi

        delta_us=$(awk -v t="${ticks[0]}" 'BEGIN{printf "%.6f", t/1e6}')
        iou_us=$(awk -v t="${ticks[1]}" 'BEGIN{printf "%.6f", t/1e6}')
        wbf_us=$(awk -v t="${ticks[2]}" 'BEGIN{printf "%.6f", t/1e6}')
        nms_us=$(awk -v t="${ticks[3]}" 'BEGIN{printf "%.6f", t/1e6}')
        total_us=$(awk -v a="$delta_us" -v b="$iou_us" -v c="$wbf_us" -v d="$nms_us" 'BEGIN{printf "%.6f", a+b+c+d}')

        echo "$fid_num,$delta_us,$iou_us,$wbf_us,$nms_us,$total_us,OK" >> "$csv"

        if [ $((frame_idx % 25)) -eq 0 ]; then
            echo "  cav$n: $frame_idx frames done..."
        fi
    done
    echo "cav$n: wrote $csv ($frame_idx frames)"
done

echo
echo "=============== FRAME SWEEP DONE ==============="
