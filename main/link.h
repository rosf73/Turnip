// Connection to the PC, Turnip's brain (pc/server.py, which also describes
// the messages). It is found and kept up in the background.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// What the PC wants the robot to do.
typedef enum {
    LINK_IDLE,
    LINK_WAIT,    // send sound, in case someone calls Turnip by its name
    LINK_LISTEN,  // send sound: someone is talking with Turnip
    LINK_THINK,   // send sound: they may go on talking until Turnip answers
    LINK_SPEAK,
} link_state_t;

// Call once, after voice_init() and after net_start() succeeded.
void link_start(void);

bool link_connected(void);

// LINK_IDLE while not connected.
link_state_t link_state(void);

// What the PC wants to open in quick tool mode; see tools_open().
typedef struct {
    uint8_t length;
    uint8_t data[15];
} link_tools_t;

// Returns true once for each time the PC asks for quick tool mode.
bool link_take_tools(link_tools_t *out);

// Tells the PC that quick tool mode starts or ends. It announces that and, at
// the start, ends the conversation.
void link_tools_mode(bool active);

// Asks for a conversation. Returns false if not connected.
bool link_talk(void);

// Tells the PC that the sound with this number has been played.
void link_sound_ended(uint8_t number);

// Sends sound: mono, 16 kHz. At most 512 samples at a time.
void link_send_sound(const int16_t *samples, size_t count);
