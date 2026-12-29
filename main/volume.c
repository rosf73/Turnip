#include "volume.h"

#include <math.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "nvs.h"
#include "voice.h"

// The loudest is all that the amplifier can be asked for. Each step below it is
// quieter by the same share, because that is how ears compare: 2 dB is just
// easy to hear, and three of them halve the voltage.
#define JUMP_DB 2.0f
#define FIRST_LEVEL 7

// What Turnip says, made by pc/make_sounds.py.
#define SOUND(name)                                                 \
    extern const uint8_t name[] asm("_binary_" #name "_ulaw_start"); \
    extern const uint8_t name##_end[] asm("_binary_" #name "_ulaw_end")
SOUND(volume_up);
SOUND(volume_down);
SOUND(volume_highest);
SOUND(volume_lowest);

static const char *TAG = "volume";
static SemaphoreHandle_t s_lock;
static int s_level = FIRST_LEVEL;

static void apply(void) {
    voice_set_volume(powf(10, (s_level - VOLUME_LOUDEST) * JUMP_DB / 20));
}

static void load(void) {
    nvs_handle_t storage;
    int8_t level;
    if (nvs_open("volume", NVS_READONLY, &storage) != ESP_OK) return;  // never changed
    if (nvs_get_i8(storage, "level", &level) == ESP_OK && level >= 0 && level <= VOLUME_LOUDEST) {
        s_level = level;
    }
    nvs_close(storage);
}

static void save(void) {
    nvs_handle_t storage;
    esp_err_t err = nvs_open("volume", NVS_READWRITE, &storage);
    if (err == ESP_OK) {
        err = nvs_set_i8(storage, "level", s_level);
        if (err == ESP_OK) err = nvs_commit(storage);
        nvs_close(storage);
    }
    if (err != ESP_OK) ESP_LOGW(TAG, "not saved: %s", esp_err_to_name(err));
}

void volume_init(void) {
    s_lock = xSemaphoreCreateMutex();
    ESP_ERROR_CHECK(s_lock ? ESP_OK : ESP_ERR_NO_MEM);
    load();
    apply();
    ESP_LOGI(TAG, "%d of %d", s_level, VOLUME_LOUDEST);
}

void volume_change(int step) {
    if (s_lock == NULL) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    int level = s_level + step;
    if (level >= 0 && level <= VOLUME_LOUDEST) {
        s_level = level;
        save();
        apply();
    }
    ESP_LOGI(TAG, "%d of %d", s_level, VOLUME_LOUDEST);
    if (step > 0 && s_level == VOLUME_LOUDEST) {
        voice_notice(volume_highest, volume_highest_end - volume_highest);
    } else if (step > 0) {
        voice_notice(volume_up, volume_up_end - volume_up);
    } else if (s_level == 0) {
        voice_notice(volume_lowest, volume_lowest_end - volume_lowest);
    } else {
        voice_notice(volume_down, volume_down_end - volume_down);
    }
    xSemaphoreGive(s_lock);
}
