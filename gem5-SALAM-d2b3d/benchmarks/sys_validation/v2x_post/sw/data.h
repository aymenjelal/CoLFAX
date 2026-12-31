#include "../defines.h"

// Input test vectors: N_DETECTIONS detections, one shared anchor class.
extern const float delta_data[N_DETECTIONS * N_DELTA_FIELDS];
extern const float anchor_data[N_ANCHOR_FIELDS];

// Raw classification logits (psm), one per detection — sigmoid is run on the
// CPU concurrently with the delta_to_boxes3d accelerator.
extern const float psm_data[N_DETECTIONS];
