// Wakes Turnip up when someone calls loudly, close to the microphone.
// The microphone is on only between wake_listen() and wake_stop().
#pragma once

#include <stdbool.h>

void wake_listen(void);
void wake_stop(void);

// Waits for the next 32 ms of sound; true when it was a wake-up call.
bool wake_heard(void);
