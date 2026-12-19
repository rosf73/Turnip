// INMP441 I2S microphone.
#pragma once

#include "esp_err.h"

void mic_init(void);

// Waits for the next block (32 ms of audio) and writes its loudness to
// *out_rms, in 24-bit sample units.
esp_err_t mic_read_rms(double *out_rms);
