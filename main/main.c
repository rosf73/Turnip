// Turnip - Turn-taking Interactive Playmate
// Step 4: offline Turnip (ESP-IDF)
//
// There is no link to the PC yet, so Turnip always behaves as in offline.c.
// The microphone is on only while it sleeps, to hear someone calling it.
// Wiring is in board_pins.h.

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#include "display.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "face.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "led.h"
#include "mic.h"
#include "offline.h"
#include "remote.h"
#include "remote_actions.h"
#include "wake.h"

static const char *TAG = "turnip";

void app_main(void) {
    printf("\nTurnip step 4: offline\n");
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
    offline_init(esp_timer_get_time() / 1000, esp_random());
    ESP_LOGI(TAG, "face up - leave it alone until it dozes off, then call it loudly");

    offline_state_t last_state = OFFLINE_AWAKE;
    while (1) {
        remote_button_t button;
        bool poked = remote_poll(&button);
        if (poked) remote_actions_run(button);
        if (last_state == OFFLINE_ASLEEP && wake_heard()) poked = true;

        int64_t now_ms = esp_timer_get_time() / 1000;
        face_pose_t pose;
        offline_state_t state = offline_update(now_ms, poked, &pose);
        face_update(&pose);
        if (state == OFFLINE_ASLEEP) {
            led_show_sleep(now_ms);
        } else {
            led_show_awake();
        }

        if (state != last_state) {
            ESP_LOGI(TAG, "offline: %s", offline_state_name(state));
            if (state == OFFLINE_ASLEEP) wake_listen();
            if (last_state == OFFLINE_ASLEEP) wake_stop();
        }
        last_state = state;
        // While asleep, waiting for the microphone already sets the pace, and a
        // pause would make it miss sound.
        if (state != OFFLINE_ASLEEP) vTaskDelay(pdMS_TO_TICKS(30));
    }
}
