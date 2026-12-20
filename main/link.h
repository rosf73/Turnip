// Connection to the PC, Turnip's brain (pc/server.py, which also describes
// the messages). It is found and kept up in the background.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// What the PC wants the robot to do.
typedef enum {
    LINK_IDLE,
    LINK_LISTEN,  // send what the microphone hears
    LINK_THINK,
    LINK_SPEAK,
} link_state_t;

// Call once, after net_start() succeeded.
void link_start(void);

bool link_connected(void);

// LINK_IDLE while not connected.
link_state_t link_state(void);

// How far the mouth should be open, 0..10.
int link_mouth(void);

// Asks for a conversation. Returns false if not connected.
bool link_talk(void);

// Sends sound: mono, 16 kHz. At most 512 samples at a time.
void link_send_sound(const int16_t *samples, size_t count);
