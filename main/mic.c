#include "mic.h"

#include "board_pins.h"
#include "driver/i2s_std.h"
#include "freertos/FreeRTOS.h"

#define SAMPLE_RATE 16000

static i2s_chan_handle_t s_rx_chan;

void mic_init(void) {
    i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    chan_cfg.dma_desc_num = 8;     // 8 x 32 ms, so that a slow moment
    chan_cfg.dma_frame_num = 511;  // elsewhere does not lose sound
    ESP_ERROR_CHECK(i2s_new_channel(&chan_cfg, NULL, &s_rx_chan));

    i2s_std_config_t std_cfg = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(SAMPLE_RATE),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_MONO),
        .gpio_cfg = {
            .mclk = I2S_GPIO_UNUSED,
            .bclk = PIN_MIC_SCK,
            .ws = PIN_MIC_WS,
            .dout = I2S_GPIO_UNUSED,
            .din = PIN_MIC_SD,
            .invert_flags = {.mclk_inv = false, .bclk_inv = false, .ws_inv = false},
        },
    };
    std_cfg.slot_cfg.slot_mask = I2S_STD_SLOT_LEFT;  // L/R tied to GND

    ESP_ERROR_CHECK(i2s_channel_init_std_mode(s_rx_chan, &std_cfg));
}

void mic_start(void) {
    ESP_ERROR_CHECK(i2s_channel_enable(s_rx_chan));
}

void mic_stop(void) {
    ESP_ERROR_CHECK(i2s_channel_disable(s_rx_chan));
}

esp_err_t mic_read(int32_t *samples, size_t count, size_t *out_count) {
    size_t bytes_read = 0;
    esp_err_t err = i2s_channel_read(s_rx_chan, samples, count * sizeof(int32_t),
                                     &bytes_read, portMAX_DELAY);
    *out_count = bytes_read / sizeof(int32_t);
    for (size_t i = 0; i < *out_count; i++) {
        samples[i] >>= 8;  // INMP441 24-bit in 32-bit slot
    }
    return err;
}
