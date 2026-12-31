# gem5-SALAM (d2b3d) — V2X post-processing accelerator

This folder is a copy of the gem5-SALAM simulator (fork `poseidon2022/gem5-SALAM-d2b3d`,
branch `dual_buffer`) with our V2X post-processing accelerator (delta→boxes3d, IoU peer
weighting, WBF, NMS). See `README.md` for upstream gem5-SALAM docs.

## Not included (regenerate or fetch separately)

| Missing | How to get it |
|---|---|
| `build/` (gem5 binary) | `scons build/ARM/gem5.opt -j$(nproc)` (step 2 below) |
| `*.o`, `*.elf`, `*.ll` | rebuilt automatically by `run_system.sh -b` |
| `BM_ARM_OUT/`, `cav_sweep_results*/` | written by every simulation run |
| Plot scripts and figures (`plot_*.py`, `*.png`, `*.pdf`) | kept out of the repo on purpose |
| `benchmarks/sys_validation/*_cav<N>/` | `./make_parallel_workers.sh` (only for parallel sweeps) |
| Per-frame inputs `sw/framesets/cav<N>/frame_inputs/` (~62 GB kidus, ~48 GB voxelnet) | not in git; copy from the lab server or regenerate (see below) |

## 1. Requirements

Docker is the easiest path; `docker/Dockerfile` installs everything (Ubuntu 20.04,
scons, `gcc-arm-none-eabi`, `llvm-12`/`clang-12`, `python3-yaml`). Native installs need the
same packages; see `README.md`.

## 2. Build

From this folder:

```bash
docker build . -f docker/Dockerfile --build-arg BUILD_TYPE=opt -t gem5-salam:opt
docker run -it --rm \
  --mount type=bind,source="$PWD",target=/workspace/gem5-SALAM \
  gem5-salam:opt bash          # add: --mount type=bind,source=/z,target=/z  for frame data

# inside the container
cd /workspace/gem5-SALAM
export M5_PATH=$PWD
scons build/ARM/gem5.opt -j$(nproc)     # ~30-60 min first time
```

## 3. Run the V2X tests (inside the container, from the repo root)

**Single run** (uses the frame already in `sw/`):

```bash
./tools/run_system.sh --bench v2x_post --bench-path benchmarks/sys_validation/v2x_post_kidus \
    -f CommInterface,NoncoherentDma -b -p out
# results: BM_ARM_OUT/benchmarks/sys_validation/v2x_post_kidus/{stats.txt,debug-trace.txt}
```

**CAV-count sweep (2–16 CAVs)**: works out of the box; inputs are in
`sw/framesets/cav<N>/*.bin`:

```bash
bash benchmarks/sys_validation/v2x_post_kidus/run_cav_sweep.sh
```

**Per-frame sweep**: needs the external frame data:

```bash
bash benchmarks/sys_validation/v2x_post_kidus/run_frame_sweep.sh --cavs 2,3 --limit 10
# (voxelnet variant: benchmarks/sys_validation/v2x_post_voxelnet/run_frame_sweep.sh)
```

It expects `sw/framesets/cav<N>/frame_inputs/f<ID>/` with `frames_input.bin/.h/.S`,
`iou_boxes.*`, `wbf_boxes.*`, `nms_real_rounds.h`. To provide it, either:
- symlink to a copy of the frame store:
  `ln -s /path/to/wbf_frame_storage/cav<N>/frame_inputs sw/framesets/cav<N>/frame_inputs`, or
- regenerate from TensorRT caches with the scripts in `sw/` (`gen_frame_inputs_from_report.sh`,
  `move_frame_dumps.sh`, `gen_iou_wbf_bins_for_frame_inputs.sh`). Pass `--cache-dir`,
  because the defaults are lab-machine paths.

To run several CAV counts in parallel, first run `./make_parallel_workers.sh --cavs 2,3,4`.

## Notes

- `tools/run_system.sh` uses Jetson AGX Thor–calibrated CPU/cache settings; override with
  `CALIB_*` env vars (e.g. `CALIB_SYS_CLOCK=2GHz`).
- `configs/SALAM/fs_<bench>.py` is generated on every run by `tools/SALAM-Configurator`; do not edit it.
