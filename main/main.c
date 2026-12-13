// Turnip - Turn-taking Interactive Playmate
// Step 1: INMP441 microphone level test (ESP-IDF, no Arduino)
//
// Wiring (as connected on 2026-12-13):
//   VDD -> 3V3 (never 5V), GND -> GND, L/R -> GND (left channel)
//   SCK -> GPIO4, WS -> GPIO5, SD -> GPIO6
//
// Serial monitor (115200): rms / peak numbers with a bar.
// Quiet vs. talking/clapping should differ a lot if the mic is alive.

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "driver/i2s_std.h"
#include "esp_err.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "turnip";

#define PIN_SCK GPIO_NUM_4
#define PIN_WS GPIO_NUM_5
#define PIN_SD GPIO_NUM_6
#define SAMPLE_RATE 16000
#define BLOCK 512

static i2s_chan_handle_t rx_chan;

static void mic_init(void) {
    i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    ESP_ERROR_CHECK(i2s_new_channel(&chan_cfg, NULL, &rx_chan));

    i2s_std_config_t std_cfg = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(SAMPLE_RATE),
        .slot_cfg = I2S_STD_MSB_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_MONO),
        .gpio_cfg = {
            .mclk = I2S_GPIO_UNUSED,
            .bclk = PIN_SCK,
            .ws = PIN_WS,
            .dout = I2S_GPIO_UNUSED,
            .din = PIN_SD,
            .invert_flags = {.mclk_inv = false, .bclk_inv = false, .ws_inv = false},
        },
    };
    // L/R pin is tied to GND, so the mic sends on the left slot.
    std_cfg.slot_cfg.slot_mask = I2S_STD_SLOT_LEFT;

    ESP_ERROR_CHECK(i2s_channel_init_std_mode(rx_chan, &std_cfg));
    ESP_ERROR_CHECK(i2s_channel_enable(rx_chan));
}

void app_main(void) {
    printf("\nTurnip step 1: microphone level test\n");
    printf("PSRAM: %u bytes\n",
           (unsigned)heap_caps_get_total_size(MALLOC_CAP_SPIRAM));

    mic_init();
    ESP_LOGI(TAG, "mic started - talk or clap");

    static int32_t samples[BLOCK];
    while (1) {
        size_t bytes_read = 0;
        esp_err_t err = i2s_channel_read(rx_chan, samples, sizeof(samples),
                                         &bytes_read, portMAX_DELAY);
        if (err != ESP_OK || bytes_read == 0) {
            continue;
        }
        size_t n = bytes_read / sizeof(int32_t);

        // INMP441 puts a 24-bit sample in the upper bits of a 32-bit slot.
        double sum_sq = 0;
        int32_t peak = 0;
        for (size_t i = 0; i < n; i++) {
            int32_t v = samples[i] >> 8;
            sum_sq += (double)v * v;
            int32_t a = v < 0 ? -v : v;
            if (a > peak) peak = a;
        }
        double rms = sqrt(sum_sq / n);

        int bars = rms > 1 ? (int)(log10(rms) * 8) - 16 : 0;
        if (bars < 0) bars = 0;
        if (bars > 50) bars = 50;

        printf("rms %8.0f  peak %8ld  ", rms, (long)peak);
        for (int i = 0; i < bars; i++) putchar('#');
        putchar('\n');

        vTaskDelay(pdMS_TO_TICKS(100));
    }
}
