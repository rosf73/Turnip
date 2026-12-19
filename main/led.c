#include "led.h"

#include <stdint.h>

#include "board_pins.h"
#include "esp_err.h"
#include "led_strip.h"

static led_strip_handle_t s_led;

void led_init(void) {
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
    ESP_ERROR_CHECK(led_strip_new_rmt_device(&strip_cfg, &rmt_cfg, &s_led));
    ESP_ERROR_CHECK(led_strip_clear(s_led));
}

void led_show_level(float level) {
    uint8_t r = (uint8_t)(level * 160);
    uint8_t g = (uint8_t)(level * 70);
    uint8_t b = (uint8_t)(10 + (1.0f - level) * 30);
    ESP_ERROR_CHECK(led_strip_set_pixel(s_led, 0, r, g, b));
    ESP_ERROR_CHECK(led_strip_refresh(s_led));
}
