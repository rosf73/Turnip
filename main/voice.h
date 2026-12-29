// Turnip's mouth: plays the voice that the PC makes (link.h) through the
// amplifier and the speaker.
//
// A sound arrives in pieces, faster than it is played, and ends with
// voice_end(). The PC sends the next one when it hears that this one is over.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Hz, 16-bit mono; the same as in pc/server.py. The amplifier knows only 8, 16,
// 32, 44.1, 48, 88.2 and 96 kHz; with 24 kHz the voice kept breaking off.
#define VOICE_RATE 32000

// on_end is called with the number given to voice_end() once everything before
// it has been heard. It runs in the task that plays.
void voice_init(void (*on_end)(uint8_t number));

// How much of a sound must have arrived before it starts: Wi-Fi is not steady.
void voice_set_ahead(int ms);

// 1 is all that the amplifier can be asked for.
void voice_set_volume(float share);

// Says something that is a part of the firmware (pc/make_sounds.py). A sound from
// the PC waits meanwhile and then goes on; an earlier notice ends.
void voice_notice(const uint8_t *ulaw, size_t count);

// Adds sound; the samples need not be aligned. Waits while there is no room.
void voice_write(const void *samples, size_t count);

// Marks the end of the sound. Nobody is told about the end of number 0.
void voice_end(uint8_t number);

// Forgets the sound that has not been played yet, but not a notice.
void voice_stop(void);

// Whether something is being played. The microphone would hear it.
bool voice_playing(void);

// How far the mouth should be open for what is being played, 0..10.
int voice_mouth(void);

// The words for when the PC is gone. It sends them in advance, piece by piece.
void voice_farewell_clear(void);
void voice_farewell_add(const void *samples, size_t count);
void voice_farewell_ready(void);
// Says them now, in place of anything else, if they have arrived completely.
void voice_farewell_play(void);
