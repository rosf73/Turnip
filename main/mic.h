// INMP441 I2S microphone. Only talk.c uses it: its job is to pass speech on to
// the PC, which turns it into text. The one thing the robot itself reacts to is
// a loud call while it sleeps (wake.h).
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

// Sets the microphone up; it stays off until mic_start().
void mic_init(void);
void mic_start(void);
void mic_stop(void);

// Waits until up to count samples are recorded (mono, 16 kHz, 24-bit values).
// *out_count is the number of samples written.
esp_err_t mic_read(int32_t *samples, size_t count, size_t *out_count);
