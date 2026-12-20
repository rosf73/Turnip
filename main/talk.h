// The robot's side of a conversation: sends what it hears while the PC wants
// to listen, and shows on its face what is going on.
#pragma once

#include <stdint.h>

#include "face.h"
#include "link.h"

void talk_init(void);

// Turns the microphone on and off; it must be free (see wake.h) when state
// becomes LINK_LISTEN. Returns once that is done.
void talk_set_state(link_state_t state);

// The face for a state other than LINK_IDLE.
face_pose_t talk_pose(link_state_t state, int mouth);
