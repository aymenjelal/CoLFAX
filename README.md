# C++ TensorRT Runner for Cooperative 3D Object Detection

A C++ runner for deploying voxel-based LiDAR 3D object detectors, such as
PointPillars and VoxelNet, with TensorRT. We use it for the inference stage of
the late-fusion cooperative perception pipeline described in the paper.

The trained models and the rest of the C++ pipeline (voxelization, box decoding
and fusion) are not included yet. We plan to add them in a later update.

## Contents

```
src/        C++ TensorRT runner
scripts/    TensorRT engine build and point cloud conversion
```

## Model format

The runner works with detectors exported to ONNX with the inputs and outputs
below. The names must match. Each model processes the point cloud of one
vehicle. N is the number of non-empty voxels and must be a dynamic dimension;
the output size H × W must be fixed.

| Tensor | Shape | Type | Description |
|---|---|---|---|
| `voxel_features` (input) | [N, 32, 4] | float32 | Up to 32 points per voxel: x, y, z, intensity |
| `voxel_coords` (input) | [N, 4] | int32 | Batch index (0), then voxel index z, y, x |
| `voxel_num_points` (input) | [N] | int32 | Number of points in each voxel |
| `psm` (output) | [1, A, H, W] | float32 | Classification score for each of A anchors, before the sigmoid |
| `rm` (output) | [1, 7A, H, W] | float32 | Box regression: 7 values per anchor |

The models in the paper use these settings, with A = 2:

| Detector | Dataset | LiDAR range (x, y, z) in m | Voxel size in m | H × W |
|---|---|---|---|---|
| PointPillars | OPV2V | ±70.4, ±40, −3 to 1 | 0.4 × 0.4 × 4 | 100 × 176 |
| VoxelNet | OPV2V | ±70.4, ±40, −3 to 1 | 0.4 × 0.4 × 0.4 | 100 × 176 |
| PointPillars | V2X-Sim | ±32, ±32, −3 to 1 | 0.4 × 0.4 × 4 | 80 × 80 |

## Build a TensorRT engine

A TensorRT engine (`.plan`) only works with the GPU and TensorRT version it was
built for, so build it on the target device. This was tested on NVIDIA Thor
with CUDA 13.0 and TensorRT 10.13.

With `trtexec`:

```bash
trtexec --onnx=model.onnx \
  --saveEngine=model.plan \
  --minShapes=voxel_features:1024x32x4,voxel_coords:1024x4,voxel_num_points:1024 \
  --optShapes=voxel_features:8192x32x4,voxel_coords:8192x4,voxel_num_points:8192 \
  --maxShapes=voxel_features:40000x32x4,voxel_coords:40000x4,voxel_num_points:40000 \
  --skipInference
```

Keep `--skipInference`. Without it, `trtexec` tests the engine on random voxel
coordinates that fall outside the grid, which causes an illegal memory access.
On Jetson, `trtexec` is in `/usr/src/tensorrt/bin`.

With the TensorRT Python API:

```bash
pip install numpy onnx   # plus the TensorRT Python package for your platform
python scripts/build_trt_engine.py \
  --onnx model.onnx --engine model.plan
```

Both build an FP32 engine that accepts 1,024 to 40,000 voxels. The C++ runner
pads smaller inputs automatically. For the Python script, `--min_n`, `--opt_n`
and `--max_n` change these limits. The script's TensorRT version must match the
C++ library that the runner links against.

## Use the runner in C++

This needs CMake 3.16+, a C++17 compiler, CUDA, the TensorRT development
headers, and LibTorch or PyTorch with CUDA support. Tested with PyTorch 2.9.1
and GCC 13.3.

Add this repository to your CMake project and link the `trt_runner` library:

```cmake
add_subdirectory(path/to/this/repository trt_runner)
target_link_libraries(your_app PRIVATE trt_runner)
```

Then pass the runner CPU tensors in the input format above:

```cpp
#include "trt_runner.hpp"

TRTRunner runner("model.plan");
TRTOut out = runner.infer(voxel_features, voxel_coords, voxel_num_points);
// out.psm, out.rm
```

Every voxel index must lie inside the model's grid, because the model does not
check them.

When configuring your project, set `Torch_DIR`:

```bash
cmake -S . -B build \
  -DCMAKE_BUILD_TYPE=Release \
  -DTorch_DIR=/path/to/torch/share/cmake/Torch
cmake --build build -j
```

If you use a PyTorch installation, `Torch_DIR` is the `Torch` folder inside the
path printed by `python -c "import torch; print(torch.utils.cmake_prefix_path)"`.

## Convert point clouds

This converts every `.pcd` file under a folder to a `.bin` file of float32
`[x, y, z, intensity]` points, stored next to the original:

```bash
pip install numpy open3d
python scripts/convert_pcd_to_bin.py --root /path/to/dataset
```

## Acknowledgements

The models in the paper were trained with
[OpenCOOD](https://github.com/DerrickXuNu/OpenCOOD) by the UCLA Mobility Lab.

## gem5-SALAM accelerator simulation

`gem5-SALAM-d2b3d/` contains the gem5-SALAM simulator with the V2X post-processing accelerator. See [gem5-SALAM-d2b3d/README_V2X.md](gem5-SALAM-d2b3d/README_V2X.md) for build and run instructions.
