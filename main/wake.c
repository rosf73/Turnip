#include "wake.h"

#include <math.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "mic.h"

// Loudest 32 ms measured after the high-pass: 328k speaking loudly, 167k in a
// normal voice, 122k at 50 cm with a TV on.
#define WAKE_RMS 200000.0
#define OUTLIER_RMS 1000000.0  // no voice is this loud: ignore the block
#define WAKE_BLOCKS 2          // in a row, so that a single click is not enough
#define LOG_RMS 100000.0       // show near misses, to help tune WAKE_RMS
#define BLOCK 512              // 32 ms

// The microphone needs a moment after it is switched on: it is trusted only
// after this many calm blocks in a row (1 s).
#define CALM_BLOCKS 31

// The raw signal slowly wanders by several 100k, far below what people can
// hear. A high-pass at 60 Hz, the same as in tests/mic_record/record.py,
// removes that and keeps the voice: 1 / (1 + 2 * pi * 60 / 16000).
#define HIGH_PASS 0.97698f

static const char *TAG = "wake";
static int s_calm_blocks;
static int s_loud_blocks;
static float s_last_in, s_last_out;  // high-pass memory

void wake_listen(void) {
    s_calm_blocks = 0;
    s_loud_blocks = 0;
    s_last_in = 0;
    s_last_out = 0;
    mic_start();
}

void wake_stop(void) {
    mic_stop();
}

static double voice_rms(const int32_t *samples, size_t count) {
    double sum_sq = 0;
    for (size_t i = 0; i < count; i++) {
        float in = (float)samples[i];
        s_last_out = HIGH_PASS * (s_last_out + in - s_last_in);
        s_last_in = in;
        sum_sq += (double)s_last_out * s_last_out;
    }
    return sqrt(sum_sq / count);
}

bool wake_heard(void) {
    static int32_t samples[BLOCK];
    size_t count;
    if (mic_read(samples, BLOCK, &count) != ESP_OK || count == 0) {
        vTaskDelay(pdMS_TO_TICKS(30));  // keep the caller from spinning
        return false;
    }
    double rms = voice_rms(samples, count);

    if (s_calm_blocks < CALM_BLOCKS) {
        s_calm_blocks = rms < WAKE_RMS ? s_calm_blocks + 1 : 0;
        if (s_calm_blocks == CALM_BLOCKS) ESP_LOGI(TAG, "listening, rms %.0f", rms);
        return false;
    }

    if (rms > LOG_RMS) ESP_LOGI(TAG, "rms %.0f (wakes at %.0f)", rms, WAKE_RMS);
    if (rms > OUTLIER_RMS) return false;
    s_loud_blocks = rms >= WAKE_RMS ? s_loud_blocks + 1 : 0;
    return s_loud_blocks >= WAKE_BLOCKS;
}
