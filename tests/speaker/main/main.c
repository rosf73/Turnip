// Turnip module test: speaker
//
// Plays do-mi-sol-do through the MAX98357A amplifier three times, each louder
// than the one before, then pauses and starts over. Even the loudest is only a
// fifth of what the amplifier can be asked for.
//
// Wiring: LRC GPIO16, BCLK GPIO17, DIN GPIO18, GND -> GND, Vin -> the 5V pin of
// the board while it runs from USB. GAIN and SD stay unconnected.

#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "driver/gpio.h"
#include "driver/i2s_std.h"
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define PIN_AMP_LRC GPIO_NUM_16
#define PIN_AMP_BCLK GPIO_NUM_17
#define PIN_AMP_DIN GPIO_NUM_18

#define SAMPLE_RATE 44100
#define NOTE_MS 350
#define FADE_MS 15  // at both ends of a note, or it would click
#define PAUSE_MS 3000
#define BLOCK 256

#define TWO_PI 6.2831853f

static const float NOTES[] = {523.25f, 659.26f, 783.99f, 1046.50f};
static const int PERCENT[] = {5, 10, 20};  // of the largest sample value

static i2s_chan_handle_t s_tx_chan;

static void amp_init(void) {
    // The microphone uses I2S port 0.
    i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_1, I2S_ROLE_MASTER);
    chan_cfg.auto_clear = true;  // silence when there is nothing to play
    ESP_ERROR_CHECK(i2s_new_channel(&chan_cfg, &s_tx_chan, NULL));

    i2s_std_config_t std_cfg = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(SAMPLE_RATE),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {
            .mclk = I2S_GPIO_UNUSED,
            .bclk = PIN_AMP_BCLK,
            .ws = PIN_AMP_LRC,
            .dout = PIN_AMP_DIN,
            .din = I2S_GPIO_UNUSED,
        },
    };
    ESP_ERROR_CHECK(i2s_channel_init_std_mode(s_tx_chan, &std_cfg));
    ESP_ERROR_CHECK(i2s_channel_enable(s_tx_chan));
}

static void play_note(float frequency, int percent) {
    static int16_t block[BLOCK * 2];  // left and right
    const int total = SAMPLE_RATE * NOTE_MS / 1000;
    const int fade = SAMPLE_RATE * FADE_MS / 1000;
    const float step = TWO_PI * frequency / SAMPLE_RATE;
    float phase = 0;

    for (int done = 0; done < total;) {
        int count = total - done < BLOCK ? total - done : BLOCK;
        for (int i = 0; i < count; i++) {
            int from_edge = done + i < total - done - i ? done + i : total - done - i;
            float volume = from_edge < fade ? (float)from_edge / fade : 1.0f;
            int16_t sample = (int16_t)(sinf(phase) * volume * INT16_MAX * percent / 100);
            block[2 * i] = sample;
            block[2 * i + 1] = sample;
            phase += step;
            if (phase > TWO_PI) phase -= TWO_PI;
        }
        size_t written;
        ESP_ERROR_CHECK(i2s_channel_write(s_tx_chan, block, count * 2 * sizeof(int16_t),
                                          &written, portMAX_DELAY));
        done += count;
    }
}

void app_main(void) {
    printf("\nTurnip speaker test: LRC %d, BCLK %d, DIN %d\n",
           PIN_AMP_LRC, PIN_AMP_BCLK, PIN_AMP_DIN);
    amp_init();
    while (1) {
        for (size_t level = 0; level < sizeof(PERCENT) / sizeof(PERCENT[0]); level++) {
            printf("volume %d%%\n", PERCENT[level]);
            for (size_t i = 0; i < sizeof(NOTES) / sizeof(NOTES[0]); i++) {
                play_note(NOTES[i], PERCENT[level]);
            }
            vTaskDelay(pdMS_TO_TICKS(700));
        }
        printf("pause\n");
        vTaskDelay(pdMS_TO_TICKS(PAUSE_MS));
    }
}
