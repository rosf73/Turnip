#include "talk.h"

#include <stdatomic.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "high_pass.h"
#include "mic.h"
#include "voice.h"
#include "wake.h"

#define BLOCK 512        // 32 ms, the most link_send_sound() takes
#define SKIP_BLOCKS 6    // 0.2 s: the microphone starts with a thump
#define QUIETER 32       // 24-bit to 16-bit, with room for a loud voice

static const char *TAG = "talk";
static TaskHandle_t s_task;
static atomic_bool s_sending;  // the PC wants to hear what is said
static atomic_bool s_asleep;   // a loud call wakes Turnip up
static atomic_bool s_woken;

static void send_block(const float *samples, size_t count) {
    static int16_t out[BLOCK];
    for (size_t i = 0; i < count; i++) {
        float value = samples[i] / QUIETER;
        out[i] = value > 32767 ? 32767 : value < -32768 ? -32768 : (int16_t)value;
    }
    link_send_sound(out, count);
}

// Returns when nobody needs the microphone any more.
static void listen(void) {
    static int32_t raw[BLOCK];
    static float samples[BLOCK];
    high_pass_t filter = {0};
    bool was_asleep = false;
    int skip = SKIP_BLOCKS;
    mic_start();
    ESP_LOGI(TAG, "microphone on");
    while (atomic_load(&s_sending) || atomic_load(&s_asleep)) {
        size_t count;
        if (mic_read(raw, BLOCK, &count) != ESP_OK) {
            vTaskDelay(pdMS_TO_TICKS(30));  // keep this task from spinning
            continue;
        }
        for (size_t i = 0; i < count; i++) samples[i] = high_pass(&filter, (float)raw[i]);

        // Turnip would hear itself.
        bool asleep = atomic_load(&s_asleep) && !voice_playing();
        if (asleep && !was_asleep) wake_reset();
        was_asleep = asleep;
        if (asleep && wake_heard(samples, count)) atomic_store(&s_woken, true);

        if (skip > 0) skip--;
        else if (atomic_load(&s_sending) && !voice_playing()) send_block(samples, count);
    }
    mic_stop();
    ESP_LOGI(TAG, "microphone off");
}

// A task of its own, so that drawing the face never makes it miss sound.
static void listen_task(void *arg) {
    while (1) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        listen();
    }
}

void talk_init(void) {
    BaseType_t ok = xTaskCreate(listen_task, "listen", 6144, NULL, 6, &s_task);
    ESP_ERROR_CHECK(ok == pdPASS ? ESP_OK : ESP_ERR_NO_MEM);
}

void talk_set_state(link_state_t state, bool asleep) {
    bool sending = state == LINK_WAIT || state == LINK_LISTEN || state == LINK_THINK;
    if (!asleep) atomic_store(&s_woken, false);  // a call only counts while asleep
    bool changed = atomic_exchange(&s_sending, sending) != sending;
    changed |= atomic_exchange(&s_asleep, asleep) != asleep;
    if (changed && (sending || asleep)) xTaskNotifyGive(s_task);
}

bool talk_woken(void) {
    return atomic_exchange(&s_woken, false);
}

bool talk_active(link_state_t state) {
    return state == LINK_LISTEN || state == LINK_THINK || state == LINK_SPEAK;
}

face_pose_t talk_pose(link_state_t state) {
    face_pose_t pose = {0};
    switch (state) {
        case LINK_IDLE:
        case LINK_WAIT:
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
            pose.mouth_step = voice_mouth();
            break;
    }
    return pose;
}
