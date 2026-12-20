#include "talk.h"

#include <stdbool.h>
#include <stddef.h>

#include "esp_err.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "high_pass.h"
#include "mic.h"

#define BLOCK 512        // 32 ms, the most link_send_sound() takes
#define SKIP_BLOCKS 6    // 0.2 s: the microphone starts with a thump
#define QUIETER 32       // 24-bit to 16-bit, with room for a loud voice

static const char *TAG = "talk";
static TaskHandle_t s_task;
static SemaphoreHandle_t s_stopped;
static volatile bool s_listening;

static void send_block(const int32_t *samples, size_t count, high_pass_t *filter, bool skip) {
    static int16_t out[BLOCK];
    for (size_t i = 0; i < count; i++) {
        float value = high_pass(filter, (float)samples[i]) / QUIETER;
        out[i] = value > 32767 ? 32767 : value < -32768 ? -32768 : (int16_t)value;
    }
    if (!skip) link_send_sound(out, count);
}

// A task of its own, so that drawing the face never makes it miss sound.
static void listen_task(void *arg) {
    static int32_t samples[BLOCK];
    while (1) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        high_pass_t filter = {0};
        mic_start();
        for (int block = 0; s_listening; block++) {
            size_t count;
            if (mic_read(samples, BLOCK, &count) != ESP_OK) {
                vTaskDelay(pdMS_TO_TICKS(30));
                continue;
            }
            send_block(samples, count, &filter, block < SKIP_BLOCKS);
        }
        mic_stop();
        xSemaphoreGive(s_stopped);
    }
}

void talk_init(void) {
    s_stopped = xSemaphoreCreateBinary();
    ESP_ERROR_CHECK(s_stopped ? ESP_OK : ESP_ERR_NO_MEM);
    xTaskCreate(listen_task, "listen", 4096, NULL, 6, &s_task);
}

void talk_set_state(link_state_t state) {
    bool listen = state == LINK_LISTEN;
    if (listen == s_listening) return;
    s_listening = listen;
    if (listen) {
        xTaskNotifyGive(s_task);
    } else {
        xSemaphoreTake(s_stopped, portMAX_DELAY);
    }
    ESP_LOGI(TAG, "microphone %s", listen ? "on" : "off");
}

face_pose_t talk_pose(link_state_t state, int mouth) {
    face_pose_t pose = {0};
    switch (state) {
        case LINK_IDLE:
            break;
        case LINK_LISTEN:
            pose.eyes = FACE_EYES_WIDE;
            break;
        case LINK_THINK:
            pose.look_x = 12;
            pose.look_y = -12;
            pose.mouth = FACE_MOUTH_FLAT;
            break;
        case LINK_SPEAK:
            pose.mouth_step = mouth;
            break;
    }
    return pose;
}
