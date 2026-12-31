#!/usr/bin/env python3
import argparse
from pathlib import Path
import numpy as np
import open3d as o3d
from concurrent.futures import ProcessPoolExecutor, as_completed

def pcd_to_bin(pcd_path: Path, overwrite: bool) -> str:
    bin_path = pcd_path.with_suffix(".bin")
    if bin_path.exists() and not overwrite:
        return f"SKIP  {pcd_path}"

    pcd = o3d.io.read_point_cloud(str(pcd_path))
    xyz = np.asarray(pcd.points, dtype=np.float32)

    col = np.asarray(pcd.colors, dtype=np.float32)
    if col.size == 0:
        intensity = np.zeros((xyz.shape[0], 1), dtype=np.float32)
    else:
        intensity = col[:, :1]  # your current convention

    arr = np.hstack([xyz, intensity]).astype(np.float32, copy=False)
    arr.tofile(str(bin_path))
    return f"OK    {pcd_path} -> {bin_path} ({xyz.shape[0]} pts)"

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--root", required=True, help="Dataset root to scan for .pcd files")
    ap.add_argument("--overwrite", action="store_true")
    ap.add_argument("--workers", type=int, default=8)
    args = ap.parse_args()

    root = Path(args.root)
    pcd_files = sorted(root.rglob("*.pcd"))
    print(f"Found {len(pcd_files)} .pcd files under {root}")

    if len(pcd_files) == 0:
        return

    with ProcessPoolExecutor(max_workers=args.workers) as ex:
        futs = [ex.submit(pcd_to_bin, p, args.overwrite) for p in pcd_files]
        for i, fut in enumerate(as_completed(futs), 1):
            msg = fut.result()
            if i % 50 == 0:
                print(f"[{i}/{len(pcd_files)}] {msg}")
    print("Done.")

if __name__ == "__main__":
    main()