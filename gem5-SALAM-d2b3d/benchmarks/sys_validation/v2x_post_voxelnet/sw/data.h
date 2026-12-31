#include "../defines.h"

// Four verified patterns are repeated to create the scalable workload.
#define TEST_PATTERN_COUNT 4
extern const int32_t delta_patterns[TEST_PATTERN_COUNT * N_DELTA_FIELDS];

// Raw classification logits (psm), one per detection — sigmoid is run on the
// CPU concurrently with the delta_to_boxes3d accelerator.
extern const float psm_patterns[TEST_PATTERN_COUNT];
