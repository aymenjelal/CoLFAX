#include "../defines.h"
#include "../v2x_post_clstr_hw_defines.h"

#define DEV_INIT  0x01
#define DEV_INTR  0x04

// Byte sizes of the three register banks
#define DELTASSIZE   (N_DELTA_FIELDS  * sizeof(float))
#define ANCHORSSIZE  (N_ANCHOR_FIELDS * sizeof(float))
#define OUTPUTSIZE   (N_OUTPUT_FIELDS * sizeof(float))
