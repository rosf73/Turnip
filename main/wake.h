// Recognizes a loud call, close to the microphone, that wakes Turnip up.
#pragma once

#include <stdbool.h>
#include <stddef.h>

// Call when the microphone or the sleep starts.
void wake_reset(void);

// samples: the next 32 ms from talk.c, after the high-pass. True when they
// complete a wake-up call.
bool wake_heard(const float *samples, size_t count);
