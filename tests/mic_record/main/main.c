// Turnip module test: microphone recording
//
// On every reset: 3 s countdown, record 5 s into PSRAM, then send the
// samples to the PC over the serial console. record.py (next to this
// project) triggers the reset and saves the result as a WAV file.
//
// Wiring is the same as the main app: SCK GPIO4, WS GPIO5, SD GPIO6,
// L/R -> GND, VDD -> 3V3.
//
// Protocol, one item per line:
//   @WAIT <seconds left>
//   @REC <seconds>
//   @DATA <sample rate> <byte count> <crc32 hex>
//   <base64 of signed 24-bit little-endian mono samples>
//   @END
//   @ERR <message>

#include <stdint.h>
#include <stdio.h>

#include "driver/gpio.h"
#include "driver/i2s_std.h"
#include "esp_err.h"
#include "esp_heap_caps.h"
#include "esp_rom_crc.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "mbedtls/base64.h"

#define PIN_MIC_SCK GPIO_NUM_4
#define PIN_MIC_WS GPIO_NUM_5
#define PIN_MIC_SD GPIO_NUM_6

#define SAMPLE_RATE 16000
#define COUNTDOWN_SEC 3
#define RECORD_SEC 5
#define BYTES_PER_SAMPLE 3
#define RECORD_SAMPLES (SAMPLE_RATE * RECORD_SEC)
#define RECORD_BYTES (RECORD_SAMPLES * BYTES_PER_SAMPLE)
#define BLOCK 512
#define LINE_BYTES 57  // 76 base64 characters

static i2s_chan_handle_t rx_chan;

static void mic_init(void) {
    i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    ESP_ERROR_CHECK(i2s_new_channel(&chan_cfg, NULL, &rx_chan));

    i2s_std_config_t std_cfg = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(SAMPLE_RATE),
        // INMP441 sends its MSB one clock after the WS edge (Philips format).
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_MONO),
        .gpio_cfg = {
            .mclk = I2S_GPIO_UNUSED,
            .bclk = PIN_MIC_SCK,
            .ws = PIN_MIC_WS,
            .dout = I2S_GPIO_UNUSED,
            .din = PIN_MIC_SD,
        },
    };
    std_cfg.slot_cfg.slot_mask = I2S_STD_SLOT_LEFT;  // L/R tied to GND

    ESP_ERROR_CHECK(i2s_channel_init_std_mode(rx_chan, &std_cfg));
    ESP_ERROR_CHECK(i2s_channel_enable(rx_chan));
}

// Reads `count` samples, packing them into `out`. Pass NULL to discard them.
static void capture(uint8_t *out, size_t count) {
    static int32_t block[BLOCK];
    while (count > 0) {
        size_t want = count < BLOCK ? count : BLOCK;
        size_t got = 0;
        ESP_ERROR_CHECK(i2s_channel_read(rx_chan, block, want * sizeof(int32_t),
                                         &got, portMAX_DELAY));
        size_t n = got / sizeof(int32_t);
        if (out != NULL) {
            for (size_t i = 0; i < n; i++) {
                uint32_t v = (uint32_t)block[i];  // 24 data bits in the top of 32
                *out++ = (uint8_t)(v >> 8);
                *out++ = (uint8_t)(v >> 16);
                *out++ = (uint8_t)(v >> 24);
            }
        }
        count -= n;
    }
}

static void send_recording(const uint8_t *data, size_t len) {
    printf("@DATA %d %u %08lx\n", SAMPLE_RATE, (unsigned)len,
           (unsigned long)esp_rom_crc32_le(0, data, len));
    int lines = 0;
    for (size_t pos = 0; pos < len; pos += LINE_BYTES) {
        unsigned char line[LINE_BYTES / 3 * 4 + 1];
        size_t n = len - pos < LINE_BYTES ? len - pos : LINE_BYTES;
        size_t written = 0;
        mbedtls_base64_encode(line, sizeof(line), &written, data + pos, n);
        printf("%s\n", (const char *)line);
        // Console output busy-waits; let the idle task run so its watchdog
        // does not print a warning into the middle of the data.
        if (++lines % 32 == 0) vTaskDelay(1);
    }
    printf("@END\n");
}

void app_main(void) {
    uint8_t *recording = heap_caps_malloc(RECORD_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (recording == NULL) {
        printf("@ERR PSRAM allocation failed - check PSRAM config\n");
        return;
    }

    mic_init();

    // Keep reading during the countdown so the mic settles and the DMA
    // buffers hold fresh audio when the recording starts.
    for (int s = COUNTDOWN_SEC; s > 0; s--) {
        printf("@WAIT %d\n", s);
        capture(NULL, SAMPLE_RATE);
    }

    printf("@REC %d\n", RECORD_SEC);
    capture(recording, RECORD_SAMPLES);
    ESP_ERROR_CHECK(i2s_channel_disable(rx_chan));

    send_recording(recording, RECORD_BYTES);
    heap_caps_free(recording);
}
