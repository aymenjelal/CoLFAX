#ifndef __DEFINES_H__
#define __DEFINES_H__

#include <stdlib.h>
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

// CHECK is disabled: delta_to_boxes3d is a FixedLatencyUnit (timing-only
// model calibrated to the verified Verilog), so the accelerator never
// writes OUTPUT and the box comparison would always fail. Re-enable if the
// real delta.ll kernel is restored in config.yml.
// #define CHECK

// Sigmoid runs inside the accelerator (fused pipeline); the former
// SIGMOID_PARALLEL/SIGMOID_SEQUENTIAL CPU modes no longer exist.

// Workload and streaming configuration.
// 35200 = one CAV's dense PointPillars anchor grid (100 x 176 x 2 rotations),
// matching the [1,14,100,176] rm tensors in the trt_cache dataset.
#ifndef N_DETECTIONS
#define N_DETECTIONS     35200
#endif
#ifndef MAX_CHUNK_SIZE
#define MAX_CHUNK_SIZE   2048
#endif

// Set to 1 for the one-box-per-invocation baseline.
#ifndef CHUNK_SIZE
#define CHUNK_SIZE       2048
#endif

// Sigmoid is fused into the accelerator pipeline: psm rides along as an
// 8th input field and prob comes back as an 8th output field (32 B/box).
#define N_DELTA_FIELDS   8   // dx  dy  dz  dd0  dd1  dd2  dyaw  psm
#define N_ANCHOR_FIELDS  8   // cx  cy  cz  d0   d1   d2   yaw   diag
#define N_OUTPUT_FIELDS  8   // x   y   z   d0   d1   d2   yaw   prob


// Fixed-point format: Q16.16 (int32_t)
//   FIXED_ONE = 1.0,  range ≈ ±32767,  resolution ≈ 1.5e-5
#define FRAC_BITS   16
#define FIXED_ONE   ((int32_t)(1 << FRAC_BITS))

// PointPillar anchor grid, encoded directly in Q16.16.
#define ANCHOR_GRID_W 176
#define ANCHOR_ROTATIONS 2
#define ANCHOR_CX_START ((int32_t)-4587520) // -70.0
#define ANCHOR_CY_START ((int32_t)-2595225) // -39.6
#define ANCHOR_STEP     ((int32_t)52428)    // 0.8
#define ANCHOR_CZ       ((int32_t)-65536)   // -1.0
#define ANCHOR_D0       ((int32_t)102236)   // 1.56
#define ANCHOR_D1       ((int32_t)104857)   // 1.6
#define ANCHOR_D2       ((int32_t)255590)   // 3.9
#define ANCHOR_YAW_1    ((int32_t)102943)   // 1.5708
#define ANCHOR_DIAG     ((int32_t)276267)   // 4.2155

#if CHUNK_SIZE < 1 || CHUNK_SIZE > MAX_CHUNK_SIZE
#error "CHUNK_SIZE must be between 1 and MAX_CHUNK_SIZE"
#endif

#endif