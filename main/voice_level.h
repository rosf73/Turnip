// Turns raw loudness (rms) into smooth values for the face and the LED.
// Both functions remember the previous block, so call each once per block.
#pragma once

// Overall level 0..1: rises at once, fades out slowly.
float voice_level_update(double rms);

// Mouth opening 0..FACE_MOUTH_MAX for face_update().
int voice_level_update_mouth(double rms);
