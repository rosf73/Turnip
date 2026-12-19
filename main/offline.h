// Turnip on its own: what it does while the PC (its brain) is not connected.
//
// It looks around and dozes off when nobody bothers it. Being poked (a remote
// button, or a loud call while asleep) wakes it up; it then looks for its
// brain and shows a "no connection" sign.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "face.h"

typedef enum {
    OFFLINE_AWAKE,
    OFFLINE_NO_LINK,   // looked for its brain and did not find it
    OFFLINE_SLEEPY,    // eyes half closed
    OFFLINE_ASLEEP,
    OFFLINE_STARTLED,  // just woken up
} offline_state_t;

// seed: any number; it varies where and when Turnip looks around.
void offline_init(int64_t now_ms, uint32_t seed);

// Call often, about every 30 ms. poked: see above.
offline_state_t offline_update(int64_t now_ms, bool poked, face_pose_t *out_pose);

const char *offline_state_name(offline_state_t state);
