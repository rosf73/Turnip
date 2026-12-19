#include "voice_level.h"

#include <math.h>
#include <stdbool.h>

#include "face.h"

// Calibrated in step 1: quiet rms ~10k-30k, voice up to ~510k.
// Keep the mouth closed below the gate. Separate open/close thresholds
// (hysteresis) stop it chattering when the level sits near one cutoff.
#define MOUTH_OPEN_RMS 70000.0
#define MOUTH_CLOSE_RMS 50000.0
#define MOUTH_FULL_RMS 500000.0

static float s_level;
static float s_mouth_smooth;
static bool s_mouth_open;

static float level_from_rms(double rms) {
    if (rms < 1) return 0;
    float level = (float)((log10(rms) - 4.0) / 1.7);
    if (level < 0) level = 0;
    if (level > 1) level = 1;
    return level;
}

static int mouth_target_from_rms(double rms, bool mouth_open) {
    if (!mouth_open) return 0;
    // Map the gated voice range (50k..500k rms) onto mouth steps 1..10.
    float t = (float)((log10(rms) - log10(MOUTH_CLOSE_RMS)) /
                      (log10(MOUTH_FULL_RMS) - log10(MOUTH_CLOSE_RMS)));
    if (t < 0) t = 0;
    if (t > 1) t = 1;
    return 1 + (int)(t * (FACE_MOUTH_MAX - 1) + 0.5f);
}

float voice_level_update(double rms) {
    float level = level_from_rms(rms);
    s_level = level > s_level ? level : s_level * 0.80f + level * 0.20f;
    return s_level;
}

int voice_level_update_mouth(double rms) {
    if (!s_mouth_open && rms >= MOUTH_OPEN_RMS) s_mouth_open = true;
    if (s_mouth_open && rms < MOUTH_CLOSE_RMS) s_mouth_open = false;

    int target = mouth_target_from_rms(rms, s_mouth_open);
    // Ease toward the target instead of jumping every block: fast
    // enough to follow speech, slow enough not to tremble.
    float ease = target > s_mouth_smooth ? 0.45f : 0.25f;
    s_mouth_smooth += ((float)target - s_mouth_smooth) * ease;
    int mouth = (int)(s_mouth_smooth + 0.5f);
    if (target == 0 && s_mouth_smooth < 0.5f) mouth = 0;
    if (mouth > FACE_MOUTH_MAX) mouth = FACE_MOUTH_MAX;
    return mouth;
}
