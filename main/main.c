// Turnip - Turn-taking Interactive Playmate
// Step 3: round display face + mic level (ESP-IDF)
//
// Assumes the common 1.28" 240x240 round SPI module driven by GC9A01
// (7 pins: VCC GND SCL SDA DC CS RST, backlight hardwired on).
// If the module label says a different controller, stop and swap the
// driver first - wiring stays the same for most SPI panels.
//
// Wiring (power OFF while wiring):
//   Display VCC -> 3V3 (not 5V), GND -> GND
//   SCL -> GPIO12 (SPI clock, despite the I2C-style label)
//   SDA -> GPIO11 (SPI MOSI, despite the I2C-style label)
//   DC  -> GPIO9, CS -> GPIO10, RST -> GPIO14
//   Mic (unchanged from step 1): SCK GPIO4, WS GPIO5, SD GPIO6
//
// Face: sky-blue smiling eyes and mouth on black, like the README drawing.
// Eyes blink, mouth opens with your voice level, onboard RGB LED (GPIO48,
// from step 2) keeps its listening/voice colours.

#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "driver/gpio.h"
#include "driver/i2s_std.h"
#include "driver/spi_master.h"
#include "esp_err.h"
#include "esp_heap_caps.h"
#include "esp_lcd_gc9a01.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "led_strip.h"

static const char *TAG = "turnip";

// If colours look scrambled on your module, flip this to 0.
#define TURNIP_SWAP_BYTES 1
// If colours look like a photo negative, flip this to 0.
#define TURNIP_INVERT_COLOR 1

#define LCD_W 240
#define LCD_H 240
#define PIN_LCD_SCL GPIO_NUM_12
#define PIN_LCD_SDA GPIO_NUM_11
#define PIN_LCD_DC GPIO_NUM_9
#define PIN_LCD_CS GPIO_NUM_10
#define PIN_LCD_RST GPIO_NUM_14

#define PIN_MIC_SCK GPIO_NUM_4
#define PIN_MIC_WS GPIO_NUM_5
#define PIN_MIC_SD GPIO_NUM_6
#define PIN_LED GPIO_NUM_48
#define SAMPLE_RATE 16000
#define BLOCK 512

static i2s_chan_handle_t rx_chan;
static led_strip_handle_t led;
static esp_lcd_panel_handle_t panel;
static uint16_t *fb;  // 240x240 RGB565 in PSRAM

static uint16_t rgb565(uint8_t r, uint8_t g, uint8_t b) {
    uint16_t c = (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
#if TURNIP_SWAP_BYTES
    c = (uint16_t)((c >> 8) | (c << 8));
#endif
    return c;
}

static void fill_ellipse(int cx, int cy, int rx, int ry, uint16_t color) {
    if (rx < 1) rx = 1;
    if (ry < 1) ry = 1;
    for (int y = cy - ry; y <= cy + ry; y++) {
        if (y < 0 || y >= LCD_H) continue;
        float dy = (float)(y - cy) / (float)ry;
        int span = (int)(rx * sqrtf(1.0f - dy * dy));
        int x0 = cx - span < 0 ? 0 : cx - span;
        int x1 = cx + span >= LCD_W ? LCD_W - 1 : cx + span;
        for (int x = x0; x <= x1; x++) fb[y * LCD_W + x] = color;
    }
}

// Thick arc with round ends. Angles in degrees, clockwise on screen:
// 0 = right, 90 = bottom, 180 = left, 270 = top.
static void draw_arc(int cx, int cy, int rx, int ry, int deg0, int deg1,
                     int thick, uint16_t color) {
    for (int deg = deg0; deg <= deg1; deg += 3) {
        float a = (float)deg * 3.14159265f / 180.0f;
        int x = (int)lroundf(cx + rx * cosf(a));
        int y = (int)lroundf(cy + ry * sinf(a));
        fill_ellipse(x, y, thick / 2, thick / 2, color);
    }
}

// Lower half of an ellipse: flat top edge at y = top, round bottom.
static void fill_bowl(int cx, int top, int rx, int ry, uint16_t color) {
    for (int y = top; y <= top + ry; y++) {
        if (y < 0 || y >= LCD_H) continue;
        float dy = (float)(y - top) / (float)ry;
        int span = (int)(rx * sqrtf(1.0f - dy * dy));
        for (int x = cx - span; x <= cx + span; x++) {
            if (x >= 0 && x < LCD_W) fb[y * LCD_W + x] = color;
        }
    }
}

// mouth_step: 0 = closed smile, 10 = wide open. blink: eyes shut.
static void draw_face(int mouth_step, bool blink) {
    uint16_t bg = rgb565(0, 0, 0);
    uint16_t line = rgb565(45, 176, 238);  // sky blue

    for (int i = 0; i < LCD_W * LCD_H; i++) fb[i] = bg;

    if (blink) {
        fill_ellipse(67, 104, 32, 4, line);
        fill_ellipse(173, 104, 32, 4, line);
    } else {
        draw_arc(67, 112, 26, 26, 195, 345, 14, line);
        draw_arc(173, 112, 26, 26, 195, 345, 14, line);
    }

    if (mouth_step <= 0) {
        draw_arc(120, 138, 42, 26, 15, 165, 12, line);
    } else {
        int ry = 26 + mouth_step * 3;  // 29..56 px tall
        fill_bowl(120, 138, 50, ry, line);
        fill_bowl(120, 150, 34, ry - 24, bg);
    }

    ESP_ERROR_CHECK(esp_lcd_panel_draw_bitmap(panel, 0, 0, LCD_W, LCD_H, fb));
}

static void lcd_init(void) {
    spi_bus_config_t bus_cfg = {
        .sclk_io_num = PIN_LCD_SCL,
        .mosi_io_num = PIN_LCD_SDA,
        .miso_io_num = -1,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = LCD_W * LCD_H * sizeof(uint16_t),
    };
    ESP_ERROR_CHECK(spi_bus_initialize(SPI2_HOST, &bus_cfg, SPI_DMA_CH_AUTO));

    esp_lcd_panel_io_handle_t io = NULL;
    esp_lcd_panel_io_spi_config_t io_cfg = {
        .dc_gpio_num = PIN_LCD_DC,
        .cs_gpio_num = PIN_LCD_CS,
        .pclk_hz = 40 * 1000 * 1000,
        .lcd_cmd_bits = 8,
        .lcd_param_bits = 8,
        .spi_mode = 0,
        .trans_queue_depth = 10,
    };
    ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)SPI2_HOST,
                                             &io_cfg, &io));

    esp_lcd_panel_dev_config_t panel_cfg = {
        .reset_gpio_num = PIN_LCD_RST,
        // If sky blue shows up orange, change RGB to BGR here.
        .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB,
        .bits_per_pixel = 16,
    };
    ESP_ERROR_CHECK(esp_lcd_new_panel_gc9a01(io, &panel_cfg, &panel));
    ESP_ERROR_CHECK(esp_lcd_panel_reset(panel));
    ESP_ERROR_CHECK(esp_lcd_panel_init(panel));
    ESP_ERROR_CHECK(esp_lcd_panel_invert_color(panel, TURNIP_INVERT_COLOR));
    // Module is mounted upside down: mirroring both axes turns it 180 degrees.
    ESP_ERROR_CHECK(esp_lcd_panel_mirror(panel, true, true));
    ESP_ERROR_CHECK(esp_lcd_panel_disp_on_off(panel, true));
}

static void mic_init(void) {
    i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    ESP_ERROR_CHECK(i2s_new_channel(&chan_cfg, NULL, &rx_chan));

    i2s_std_config_t std_cfg = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(SAMPLE_RATE),
        .slot_cfg = I2S_STD_MSB_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_MONO),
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

    ESP_ERROR_CHECK(i2s_channel_init_std_mode(rx_chan, &std_cfg));
    ESP_ERROR_CHECK(i2s_channel_enable(rx_chan));
}

static void led_init(void) {
    led_strip_config_t strip_cfg = {
        .strip_gpio_num = PIN_LED,
        .max_leds = 1,
        .color_component_format = LED_STRIP_COLOR_COMPONENT_FMT_GRB,
        .led_model = LED_MODEL_WS2812,
        .flags.invert_out = false,
    };
    led_strip_rmt_config_t rmt_cfg = {
        .clk_src = RMT_CLK_SRC_DEFAULT,
        .resolution_hz = 10 * 1000 * 1000,
        .flags.with_dma = false,
    };
    ESP_ERROR_CHECK(led_strip_new_rmt_device(&strip_cfg, &rmt_cfg, &led));
    ESP_ERROR_CHECK(led_strip_clear(led));
}

// Calibrated in step 1: quiet rms ~10k-30k, voice up to ~510k.
// Keep the mouth closed below the gate. Separate open/close thresholds
// (hysteresis) stop it chattering when the level sits near one cutoff.
#define MOUTH_OPEN_RMS 70000.0
#define MOUTH_CLOSE_RMS 50000.0

static float level_from_rms(double rms) {
    if (rms < 1) return 0;
    float level = (float)((log10(rms) - 4.0) / 1.7);
    if (level < 0) level = 0;
    if (level > 1) level = 1;
    return level;
}

static int mouth_target_from_rms(double rms, bool mouth_open) {
    if (!mouth_open) return 0;
    // Map the gated voice range (50k..500k rms) onto mouth steps 1..10.
    float t = (float)((log10(rms) - log10(MOUTH_CLOSE_RMS)) /
                      (log10(500000.0) - log10(MOUTH_CLOSE_RMS)));
    if (t < 0) t = 0;
    if (t > 1) t = 1;
    return 1 + (int)(t * 9.0f + 0.5f);
}

void app_main(void) {
    printf("\nTurnip step 3: round display face + mic level\n");
    printf("PSRAM: %u bytes\n",
           (unsigned)heap_caps_get_total_size(MALLOC_CAP_SPIRAM));

    fb = heap_caps_malloc(LCD_W * LCD_H * sizeof(uint16_t),
                          MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (fb == NULL) {
        ESP_LOGE(TAG, "framebuffer alloc failed - check PSRAM config");
        return;
    }

    lcd_init();
    led_init();
    mic_init();
    draw_face(0, false);
    ESP_LOGI(TAG, "face up - talk and watch the mouth");

    static int32_t samples[BLOCK];
    float smooth = 0;
    float mouth_smooth = 0;
    bool mouth_open = false;
    int last_mouth = -1;
    bool last_blink = false;
    int64_t boot_us = esp_timer_get_time();

    while (1) {
        size_t bytes_read = 0;
        esp_err_t err = i2s_channel_read(rx_chan, samples, sizeof(samples),
                                         &bytes_read, portMAX_DELAY);
        if (err != ESP_OK || bytes_read == 0) continue;
        size_t n = bytes_read / sizeof(int32_t);

        double sum_sq = 0;
        for (size_t i = 0; i < n; i++) {
            int32_t v = samples[i] >> 8;  // INMP441 24-bit in 32-bit slot
            sum_sq += (double)v * v;
        }
        double rms = sqrt(sum_sq / n);

        float level = level_from_rms(rms);
        smooth = level > smooth ? level : smooth * 0.80f + level * 0.20f;

        // Blink for ~150ms every ~3.4s.
        int64_t t_ms = (esp_timer_get_time() - boot_us) / 1000;
        bool blink = (t_ms % 3400) < 150;
        if (!mouth_open && rms >= MOUTH_OPEN_RMS) mouth_open = true;
        if (mouth_open && rms < MOUTH_CLOSE_RMS) mouth_open = false;

        int mouth_target = mouth_target_from_rms(rms, mouth_open);
        // Ease toward the target instead of jumping every block: fast
        // enough to follow speech, slow enough not to tremble.
        float ease = mouth_target > mouth_smooth ? 0.45f : 0.25f;
        mouth_smooth += ((float)mouth_target - mouth_smooth) * ease;
        int mouth = (int)(mouth_smooth + 0.5f);
        if (mouth_target == 0 && mouth_smooth < 0.5f) mouth = 0;
        if (mouth > 10) mouth = 10;

        if (mouth != last_mouth || blink != last_blink) {
            draw_face(mouth, blink);
            last_mouth = mouth;
            last_blink = blink;
        }

        uint8_t r = (uint8_t)(smooth * 160);
        uint8_t g = (uint8_t)(smooth * 70);
        uint8_t b = (uint8_t)(10 + (1.0f - smooth) * 30);
        ESP_ERROR_CHECK(led_strip_set_pixel(led, 0, r, g, b));
        ESP_ERROR_CHECK(led_strip_refresh(led));

        printf("rms %8.0f  level %.2f  mouth %d\n", rms, smooth, mouth);
        vTaskDelay(pdMS_TO_TICKS(30));
    }
}
