#include "wake.h"

#include <math.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "high_pass.h"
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

static const char *TAG = "wake";
static int s_calm_blocks;
static int s_loud_blocks;
static high_pass_t s_filter;

void wake_listen(void) {
    s_calm_blocks = 0;
    s_loud_blocks = 0;
    s_filter = (high_pass_t){0};
    mic_start();
}

void wake_stop(void) {
    mic_stop();
}

static double voice_rms(const int32_t *samples, size_t count) {
    double sum_sq = 0;
    for (size_t i = 0; i < count; i++) {
        double value = high_pass(&s_filter, (float)samples[i]);
        sum_sq += value * value;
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
