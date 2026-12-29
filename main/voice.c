#include "voice.h"

#include <math.h>
#include <stdatomic.h>
#include <string.h>

#include "board_pins.h"
#include "driver/i2s_std.h"
#include "esp_err.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#define ROOM (30 * VOICE_RATE)           // samples waiting to be played
#define FAREWELL_ROOM (10 * VOICE_RATE)
#define BLOCK (VOICE_RATE / 50)          // 20 ms
#define DMA_BLOCKS 3
#define DRAIN_MS (DMA_BLOCKS * 20 + 20)  // until the last block has been heard
#define OFF_AFTER_MS 1000                // the amplifier rests while its clock stands still
#define FULL_WAIT_MS 2000

#define MOUTH_BLOCKS 3       // moves every 60 ms
#define MOUTH_FULL_RMS 6000  // loudness that opens the mouth fully

static const char *TAG = "voice";
static i2s_chan_handle_t s_tx_chan;
static TaskHandle_t s_task;
static void (*s_on_end)(uint8_t number);
static atomic_bool s_playing;
static atomic_int s_mouth;
static atomic_int s_gain;  // of 1 << 15, see voice_set_volume()
static atomic_int s_ahead = VOICE_RATE / 10;  // samples, see voice_set_ahead()

static SemaphoreHandle_t s_lock;  // guards what follows
static int16_t *s_ring;
static size_t s_first, s_count;
static int s_end = -1;  // number of the sound that ends with the ring, or -1
static const uint8_t *s_notice;  // what is left of it, see voice_notice()
static size_t s_notice_count;
static bool s_notice_over;  // the end of a notice has not been dealt with yet

// How well the current sound arrives.
static size_t s_arrived;
static int64_t s_first_us, s_last_us;  // when its first and last piece came
static int s_gaps;                     // times it had to stop and wait for more

// Only the task that talks to the PC uses these.
static int16_t *s_farewell;
static size_t s_farewell_count;
static bool s_farewell_ready;

static int16_t from_ulaw(uint8_t code) {
    code = ~code;
    int size = ((((code & 15) << 3) + 132) << (code >> 4 & 7)) - 132;
    return code & 128 ? -size : size;
}

// Takes up to BLOCK samples. Returns 0 while there is nothing to play, and then
// the number of the sound that has just ended, or -1, in out_end.
static size_t take(int16_t *out, bool flowing, int *out_end) {
    xSemaphoreTake(s_lock, portMAX_DELAY);
    *out_end = -1;
    if (s_notice_count > 0) {
        size_t count = s_notice_count < BLOCK ? s_notice_count : BLOCK;
        for (size_t i = 0; i < count; i++) out[i] = from_ulaw(s_notice[i]);
        s_notice += count;
        s_notice_count -= count;
        s_notice_over = s_notice_count == 0;
        xSemaphoreGive(s_lock);
        return count;
    }
    bool enough = flowing || s_end >= 0 || (int)s_count >= atomic_load(&s_ahead);
    size_t count = !enough ? 0 : s_count < BLOCK ? s_count : BLOCK;
    for (size_t i = 0; i < count; i++) {
        out[i] = s_ring[s_first];
        s_first = (s_first + 1) % ROOM;
    }
    s_count -= count;
    if (flowing && count == 0 && s_end < 0 && !s_notice_over && atomic_load(&s_playing)) s_gaps++;
    if (count == 0 && s_count == 0) {
        *out_end = s_end < 0 && s_notice_over ? 0 : s_end;
        s_end = -1;
        s_notice_over = false;
    }
    xSemaphoreGive(s_lock);
    return count;
}

// Waits until there is room for the block.
static void play(const int16_t *samples, size_t count) {
    static int16_t out[BLOCK * 2];  // left and right
    int gain = atomic_load(&s_gain);
    for (size_t i = 0; i < count; i++) {
        out[2 * i] = out[2 * i + 1] = samples[i] * gain / (1 << 15);
    }
    size_t written;
    ESP_ERROR_CHECK(i2s_channel_write(s_tx_chan, out, count * 2 * sizeof(int16_t),
                                      &written, portMAX_DELAY));
}

static void move_mouth(const int16_t *samples, size_t count) {
    static float energy;
    static size_t heard, blocks;
    for (size_t i = 0; i < count; i++) energy += (float)samples[i] * samples[i];
    heard += count;
    if (++blocks < MOUTH_BLOCKS) return;
    int step = (int)lroundf(sqrtf(energy / heard) / MOUTH_FULL_RMS * 10);
    atomic_store(&s_mouth, step > 10 ? 10 : step);
    energy = 0;
    heard = blocks = 0;
}

static void finish(int number) {
    vTaskDelay(pdMS_TO_TICKS(DRAIN_MS));
    xSemaphoreTake(s_lock, portMAX_DELAY);
    size_t arrived = s_arrived;
    int took_ms = (s_last_us - s_first_us) / 1000, gaps = s_gaps;
    if (s_count == 0 && s_end < 0 && s_notice_count == 0 && !s_notice_over) {
        atomic_store(&s_playing, false);
        s_arrived = s_gaps = 0;
    }
    xSemaphoreGive(s_lock);
    if (arrived > 0) ESP_LOGI(TAG, "said %d ms, which arrived in %d ms, with %d gaps",
             (int)(arrived * 1000 / VOICE_RATE), took_ms, gaps);
    if (number > 0) s_on_end((uint8_t)number);
}

static void voice_task(void *arg) {
    static int16_t block[BLOCK];
    static const int16_t silence[BLOCK];
    bool on = false, flowing = false;
    while (1) {
        int end;
        size_t count = take(block, flowing, &end);
        flowing = count > 0;
        if (flowing) {
            if (!on) {
                ESP_ERROR_CHECK(i2s_channel_enable(s_tx_chan));
                play(silence, BLOCK);  // the amplifier needs a moment to wake up
            }
            on = true;
            move_mouth(block, count);
            play(block, count);
            continue;
        }
        atomic_store(&s_mouth, 0);
        if (end >= 0) {
            finish(end);
        } else if (ulTaskNotifyTake(pdTRUE, on ? pdMS_TO_TICKS(OFF_AFTER_MS)
                                               : portMAX_DELAY) == 0) {
            ESP_ERROR_CHECK(i2s_channel_disable(s_tx_chan));
            on = false;
        }
    }
}

void voice_init(void (*on_end)(uint8_t number)) {
    s_on_end = on_end;
    s_lock = xSemaphoreCreateMutex();
    s_ring = heap_caps_malloc(ROOM * sizeof(int16_t), MALLOC_CAP_SPIRAM);
    s_farewell = heap_caps_malloc(FAREWELL_ROOM * sizeof(int16_t), MALLOC_CAP_SPIRAM);
    ESP_ERROR_CHECK(s_lock && s_ring && s_farewell ? ESP_OK : ESP_ERR_NO_MEM);

    // The microphone uses I2S port 0.
    i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_1, I2S_ROLE_MASTER);
    chan_cfg.dma_desc_num = DMA_BLOCKS;
    chan_cfg.dma_frame_num = BLOCK;
    chan_cfg.auto_clear = true;  // silence when there is nothing to play
    ESP_ERROR_CHECK(i2s_new_channel(&chan_cfg, &s_tx_chan, NULL));

    i2s_std_config_t std_cfg = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(VOICE_RATE),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {
            .mclk = I2S_GPIO_UNUSED,
            .bclk = PIN_AMP_BCLK,
            .ws = PIN_AMP_LRC,
            .dout = PIN_AMP_DIN,
            .din = I2S_GPIO_UNUSED,
        },
    };
    ESP_ERROR_CHECK(i2s_channel_init_std_mode(s_tx_chan, &std_cfg));
    BaseType_t ok = xTaskCreate(voice_task, "voice", 4096, NULL, 7, &s_task);
    ESP_ERROR_CHECK(ok == pdPASS ? ESP_OK : ESP_ERR_NO_MEM);
}

void voice_set_volume(float share) {
    atomic_store(&s_gain, lroundf(share * (1 << 15)));
}

void voice_notice(const uint8_t *ulaw, size_t count) {
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_notice = ulaw;
    s_notice_count = count;
    atomic_store(&s_playing, true);
    xSemaphoreGive(s_lock);
    xTaskNotifyGive(s_task);
}

void voice_set_ahead(int ms) {
    atomic_store(&s_ahead, ms * (VOICE_RATE / 1000));
}

void voice_write(const void *samples, size_t count) {
    const uint8_t *in = samples;
    for (int waited_ms = 0; count > 0 && waited_ms < FULL_WAIT_MS; waited_ms += 10) {
        xSemaphoreTake(s_lock, portMAX_DELAY);
        size_t added = count < ROOM - s_count ? count : ROOM - s_count;
        for (size_t i = 0; i < added; i++) {
            memcpy(&s_ring[(s_first + s_count + i) % ROOM], in + 2 * i, 2);
        }
        s_count += added;
        if (added > 0) atomic_store(&s_playing, true);
        s_last_us = esp_timer_get_time();
        if (s_arrived == 0) s_first_us = s_last_us;
        s_arrived += added;
        xSemaphoreGive(s_lock);
        xTaskNotifyGive(s_task);
        in += 2 * added;
        count -= added;
        if (count > 0) vTaskDelay(pdMS_TO_TICKS(10));
    }
}

void voice_end(uint8_t number) {
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_end = number;
    xSemaphoreGive(s_lock);
    xTaskNotifyGive(s_task);
}

void voice_stop(void) {
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_count = 0;
    s_end = -1;
    s_arrived = s_gaps = 0;
    atomic_store(&s_playing, s_notice_count > 0 || s_notice_over);
    xSemaphoreGive(s_lock);
    xTaskNotifyGive(s_task);
}

bool voice_playing(void) {
    return atomic_load(&s_playing);
}

int voice_mouth(void) {
    return atomic_load(&s_mouth);
}

void voice_farewell_clear(void) {
    s_farewell_count = 0;
    s_farewell_ready = false;
}

void voice_farewell_add(const void *samples, size_t count) {
    if (count > FAREWELL_ROOM - s_farewell_count) count = FAREWELL_ROOM - s_farewell_count;
    memcpy(s_farewell + s_farewell_count, samples, count * sizeof(int16_t));
    s_farewell_count += count;
}

void voice_farewell_ready(void) {
    s_farewell_ready = s_farewell_count > 0;
}

void voice_farewell_play(void) {
    if (!s_farewell_ready) return;
    voice_stop();
    voice_write(s_farewell, s_farewell_count);
    voice_end(0);
}
