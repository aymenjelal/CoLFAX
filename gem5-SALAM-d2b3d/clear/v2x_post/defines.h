#ifndef __DEFINES_H__
#define __DEFINES_H__

#include <stdlib.h>
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#define CHECK

// Comment out to run sigmoid sequentially (after the accelerator finishes)
// instead of overlapping it with the delta_to_boxes3d run.
//#define SIGMOID_PARALLEL

// Number of anchor boxes processed per invocation.
// Keep small for sim validation; real V2X uses H*W*A (e.g. 35200).
#define N_DETECTIONS     4

#define N_DELTA_FIELDS   7   // dx  dy  dz  dd0  dd1  dd2  dyaw
#define N_ANCHOR_FIELDS  8   // cx  cy  cz  d0   d1   d2   yaw  diag
#define N_OUTPUT_FIELDS  7   // x   y   z   d0   d1   d2   yaw

#endif
