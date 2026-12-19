// Turnip - Turn-taking Interactive Playmate
// Step 3: round display face + mic level (ESP-IDF)
//
// Eyes blink, the mouth opens with your voice level, and the onboard RGB
// LED shows listening/voice colours. Wiring is in board_pins.h.

#include <stdio.h>

#include "display.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "face.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "led.h"
#include "mic.h"
#include "remote.h"
#include "remote_actions.h"
#include "voice_level.h"

static const char *TAG = "turnip";

void app_main(void) {
    printf("\nTurnip step 3: round display face + mic level\n");
    printf("PSRAM: %u bytes\n",
           (unsigned)heap_caps_get_total_size(MALLOC_CAP_SPIRAM));

    if (display_init() != ESP_OK) {
        ESP_LOGE(TAG, "framebuffer alloc failed - check PSRAM config");
        return;
    }
    led_init();
    mic_init();
    remote_init();
    face_init();
    ESP_LOGI(TAG, "face up - talk and watch the mouth");

    while (1) {
        remote_button_t button;
        if (remote_poll(&button)) remote_actions_run(button);

        double rms;
        if (mic_read_rms(&rms) != ESP_OK) continue;

        float level = voice_level_update(rms);
        int mouth = voice_level_update_mouth(rms);

        face_update(mouth);
        led_show_level(level);

        printf("rms %8.0f  level %.2f  mouth %d\n", rms, level, mouth);
        vTaskDelay(pdMS_TO_TICKS(30));
    }
}
