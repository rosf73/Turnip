// The robot's ear and its side of a conversation: sends the PC what the
// microphone hears, and shows on its face what is going on.
//
// The PC decides when it wants sound (link_state_t). While Turnip sleeps the
// robot itself also listens, for a loud call (wake.h). It hears nothing while
// it speaks (voice.h).
#pragma once

#include <stdbool.h>

#include "face.h"
#include "link.h"

void talk_init(void);

// Turns the microphone on and off as needed. Call often.
void talk_set_state(link_state_t state, bool asleep);

// Returns true once for each loud call while asleep.
bool talk_woken(void);

// Whether Turnip and someone are in a conversation.
bool talk_active(link_state_t state);

// The face for a state in which talk_active() is true.
face_pose_t talk_pose(link_state_t state);
