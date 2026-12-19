// Turnip's face: round sky-blue eyes and a mouth on black. The eyes blink
// on their own, turning into smiling arches for a moment.
// Needs display_init() first.
#pragma once

#define FACE_MOUTH_MAX 10

// Draws the resting face and starts the blink timer.
void face_init(void);

// mouth_step: 0 = closed smile, FACE_MOUTH_MAX = wide open.
// Call regularly; redraws only when the mouth or the eyes changed.
void face_update(int mouth_step);
