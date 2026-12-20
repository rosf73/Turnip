// Turnip - Turn-taking Interactive Playmate
// Step 5: conversation through the PC (ESP-IDF)
//
// Pressing the record button starts a conversation; the PC (pc/server.py)
// does the understanding and the talking. The rest of the time, or without
// the PC, Turnip behaves as in offline.c. All this is friend mode; in quick
// tool mode (tools.c) a menu takes the place of the face.
// Wiring is in board_pins.h, the Wi-Fi password in wifi_secrets.h.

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
#include "link.h"
#include "mic.h"
#include "net.h"
#include "offline.h"
#include "remote.h"
#include "remote_actions.h"
#include "talk.h"
#include "tools.h"
#include "wake.h"

static const char *TAG = "turnip";

static void show_led(link_state_t talk, offline_state_t idle, int64_t now_ms) {
    if (talk == LINK_LISTEN) {
        led_show_listening();
    } else if (talk == LINK_IDLE && idle == OFFLINE_ASLEEP) {
        led_show_sleep(now_ms);
    } else {
        led_show_awake();
    }
}

void app_main(void) {
    printf("\nTurnip step 5: conversation\n");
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
    talk_init();
    offline_init(esp_timer_get_time() / 1000, esp_random());
    if (net_start()) link_start();
    ESP_LOGI(TAG, "face up");

    offline_state_t last_idle = OFFLINE_AWAKE;
    bool asleep = false;  // the microphone belongs to wake.c
    bool last_tools = false;
    while (1) {
        int64_t now_ms = esp_timer_get_time() / 1000;
        remote_button_t button;
        bool poked = remote_poll(&button);
        if (poked && tools_active()) {
            tools_button(button);
        } else if (poked) {
            remote_actions_run(button);
            if (button == REMOTE_RECORD && !link_connected()) offline_show_no_link(now_ms);
        }
        if (asleep && wake_heard()) poked = true;

        link_tools_t request;
        if (link_take_tools(&request) && !tools_active()) {
            tools_open(request.data, request.length);
        }
        bool tools = tools_active();
        if (tools != last_tools) {
            link_tools_mode(tools);
            if (!tools) face_refresh();
        }
        last_tools = tools;

        link_state_t talk = tools ? LINK_IDLE : link_state();
        if (talk != LINK_IDLE || tools) poked = true;  // keeps it awake
        face_pose_t pose;
        offline_state_t idle = offline_update(now_ms, poked, link_connected(), &pose);
        if (idle != last_idle) ESP_LOGI(TAG, "idle: %s", offline_state_name(idle));
        last_idle = idle;

        if (asleep && idle != OFFLINE_ASLEEP) wake_stop();
        talk_set_state(talk);
        if (!asleep && idle == OFFLINE_ASLEEP) wake_listen();
        asleep = idle == OFFLINE_ASLEEP;

        if (talk != LINK_IDLE) pose = talk_pose(talk, link_mouth());
        if (tools) tools_update(now_ms);
        else face_update(&pose);
        show_led(talk, idle, now_ms);
        // While asleep, waiting for the microphone already sets the pace, and a
        // pause would make it miss sound.
        if (!asleep) vTaskDelay(pdMS_TO_TICKS(tools ? 10 : 30));
    }
}
