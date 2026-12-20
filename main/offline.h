// Turnip on its own: what it does while nobody talks with it.
//
// It looks around and dozes off when nobody bothers it. Being poked (a remote
// button, or a loud call while asleep) wakes it up. If the PC (its brain) is
// not connected, it then shows a "no connection" sign, as it also does when
// the connection is lost or when it is asked to talk without one.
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

// Call often, about every 30 ms. poked: see above. connected: to the PC.
offline_state_t offline_update(int64_t now_ms, bool poked, bool connected,
                               face_pose_t *out_pose);

// Shows the "no connection" sign now, unless it is asleep.
void offline_show_no_link(int64_t now_ms);

const char *offline_state_name(offline_state_t state);
