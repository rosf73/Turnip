// The original robot's infrared remote: turns signals into button presses.
// What each button does lives in remote_actions.c.
#pragma once

#include <stdbool.h>

// Values are the button codes listed in docs/remote-controller.md.
typedef enum {
    REMOTE_UP = 0xF2,
    REMOTE_RIGHT = 0xE8,
    REMOTE_DOWN = 0xF1,
    REMOTE_LEFT = 0xE7,
    REMOTE_PATH = 0xF4,
    REMOTE_MOUSE = 0xE3,
    REMOTE_VOLUME_UP = 0xF0,
    REMOTE_VOLUME_DOWN = 0xEF,
    REMOTE_123_321 = 0xE4,
    REMOTE_DANCE_1 = 0xDF,
    REMOTE_DANCE_2 = 0xDE,
    REMOTE_DANCE_3 = 0xDD,
    REMOTE_SONG_1 = 0xEA,
    REMOTE_SONG_2 = 0xE9,
    REMOTE_SONG_3 = 0xE0,
    REMOTE_VOICE_1 = 0xE2,
    REMOTE_VOICE_2 = 0xE1,
    REMOTE_VOICE_3 = 0xEC,
    REMOTE_RECORD = 0xEB,
} remote_button_t;

void remote_init(void);

// Returns true and sets *out_button if a button was pressed since the last
// call. Never waits, so call it regularly from the main loop.
bool remote_poll(remote_button_t *out_button);
