#include "../defines.h"
#include "../v2x_post_clstr_hw_defines.h"

#define DEV_INIT  0x01
#define DEV_INTR  0x04

// Byte sizes of the on-chip buffers (Q16.16 fixed-point: int32_t per field)
#define DELTASSIZE   (N_DETECTIONS * N_DELTA_FIELDS  * sizeof(int32_t))
#define ANCHORSSIZE  (N_DETECTIONS * N_ANCHOR_FIELDS * sizeof(int32_t))
#define OUTPUTSIZE   (N_DETECTIONS * N_OUTPUT_FIELDS * sizeof(int32_t))
