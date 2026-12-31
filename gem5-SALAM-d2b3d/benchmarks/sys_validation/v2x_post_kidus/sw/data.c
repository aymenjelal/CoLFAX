#include "data.h"

/* Convert a float literal to Q16.16 (int32_t) at compile time */
#define FXP(f)  ((int32_t)((f) * 65536.0f))

/*
 * 4 test detections.  All anchors share d1=3.0, d2=4.0 so that
 * diag = sqrt(3^2 + 4^2) = 5.0 exactly, giving clean expected values.
 * All values are Q16.16 fixed-point (int32_t).
 *
 * Layout per row: [dx, dy, dz, dd0, dd1, dd2, dyaw]
 */
const int32_t delta_patterns[TEST_PATTERN_COUNT * N_DELTA_FIELDS] = {
    /* det 0 — zero deltas: output == anchor centre / dims */
    FXP( 0.0f), FXP( 0.0f), FXP( 0.0f), FXP(0.0f), FXP(0.0f), FXP(0.0f), FXP(0.0f),
    /* det 1 — pure x/y translation */
    FXP( 0.2f), FXP( 0.4f), FXP( 0.0f), FXP(0.0f), FXP(0.0f), FXP(0.0f), FXP(0.0f),
    /* det 2 — z translation + dimension scaling */
    FXP( 0.0f), FXP( 0.0f), FXP( 0.5f), FXP(0.1f), FXP(0.2f), FXP(0.3f), FXP(0.0f),
    /* det 3 — negative translation + yaw rotation */
    FXP(-0.1f), FXP( 0.2f), FXP(-0.3f), FXP(0.0f), FXP(0.0f), FXP(0.0f), FXP(0.785f),
};

/* Raw classification logits — sigmoid applied on CPU concurrently with HW. */
const float psm_patterns[TEST_PATTERN_COUNT] = {
    0.0f, 2.0f, -1.5f, 5.0f,
};
