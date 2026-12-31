#!/usr/bin/env python3
"""
gen_synthetic_framesets.py -- build cav<N> framesets for CAV counts that
don't exist as a single frame in the real dataset (max 7 CAVs), by staging
a subset of a synthetic cache's CAV files and handing that off to the
unmodified gen_frames.py.

The synthetic cache (e.g. ~/I2V/trt_cache_synthetic) layers extra
"synthetic" CAV ids (>= 9000) on top of a frame's real CAV ids (< 9000).
gen_frames.py always takes every CAV file present for a frame id, so to
get an intermediate count N we symlink just the real CAVs plus the first
(N - num_real) synthetic CAVs into a temp dir and point gen_frames.py at
that instead of the full cache.

Usage:
    ./gen_synthetic_framesets.py --cache-dir ~/I2V/trt_cache_synthetic \
        --frame-id 001234 --counts 8,9,10,11,12,13,14,15,16 \
        --out-base sw/framesets
"""
import argparse
import os
import re
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
GEN_FRAMES = os.path.join(HERE, "gen_frames.py")
SYNTHETIC_THRESHOLD = 9000


def cavs_for_frame(cache_dir, frame_id):
    pat = re.compile(rf"^f{frame_id}_c(\d+)_rm\.bin$")
    ids = [m.group(1) for name in os.listdir(cache_dir)
           if (m := pat.match(name))]
    return sorted(ids, key=int)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--cache-dir", required=True)
    ap.add_argument("--frame-id", required=True, help="e.g. 001234")
    ap.add_argument("--counts", required=True,
                     help="comma-separated target CAV counts, e.g. 8,9,10")
    ap.add_argument("--out-base", default=os.path.join(HERE, "framesets"))
    args = ap.parse_args()

    cache_dir = os.path.abspath(args.cache_dir)
    fid = args.frame_id
    all_cavs = cavs_for_frame(cache_dir, fid)
    if not all_cavs:
        sys.exit(f"no CAV files found for frame f{fid} in {cache_dir}")

    real = [c for c in all_cavs if int(c) < SYNTHETIC_THRESHOLD]
    synth = [c for c in all_cavs if int(c) >= SYNTHETIC_THRESHOLD]
    print(f"frame f{fid}: {len(real)} real CAVs {real}, "
          f"{len(synth)} synthetic CAVs available {synth}")

    counts = [int(c) for c in args.counts.split(",")]
    for n in counts:
        n_synth = n - len(real)
        if n_synth < 0:
            sys.exit(f"count {n} < {len(real)} real CAVs, can't subtract synthetic CAVs")
        if n_synth > len(synth):
            sys.exit(f"count {n} needs {n_synth} synthetic CAVs, only {len(synth)} available")

        chosen = real + synth[:n_synth]
        out_dir = os.path.join(args.out_base, f"cav{n}")
        os.makedirs(out_dir, exist_ok=True)

        with tempfile.TemporaryDirectory(prefix=f"cav{n}_stage_") as stage:
            for cav in chosen:
                for suffix in ("rm", "psm"):
                    name = f"f{fid}_c{cav}_{suffix}.bin"
                    os.symlink(os.path.join(cache_dir, name),
                               os.path.join(stage, name))

            print(f"\n=== cav{n}: {len(chosen)} CAVs ({len(real)} real + {n_synth} synthetic) ===")
            subprocess.run([sys.executable, GEN_FRAMES,
                             "--cache-dir", stage,
                             "--frames", f"f{fid}",
                             "--out-dir", out_dir], check=True)


if __name__ == "__main__":
    main()
