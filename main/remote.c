// Signal format (measured with tests/ir_remote): a 3.1 ms mark and 1.05 ms
// space, then 32 bits, least significant first. A bit is a 0.5 ms mark
// followed by a 0.5 ms (0) or 1.6 ms (1) space. The bytes are the button
// code, its inverse, 0xFE and 0x01. Each press sends the frame twice.

#include "remote.h"

#include <stdint.h>

#include "board_pins.h"
#include "driver/rmt_rx.h"
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"

#define MAX_SYMBOLS 192  // all four 48-symbol receive blocks of the ESP32-S3
#define FRAME_PULSES 68  // start (2) + 32 bits (64) + gap before the repeat (2)
#define REMOTE_ID 0x01FE

static const rmt_receive_config_t s_recv_cfg = {
    .signal_range_min_ns = 1250,               // shorter = glitch
    .signal_range_max_ns = 15 * 1000 * 1000,  // longer = end of signal
};

static rmt_channel_handle_t s_chan;
static QueueHandle_t s_done_queue;
static rmt_symbol_word_t s_symbols[MAX_SYMBOLS];
static int s_pulses[MAX_SYMBOLS * 2];  // microseconds: mark, space, mark, ...

static bool on_recv_done(rmt_channel_handle_t chan, const rmt_rx_done_event_data_t *event,
                         void *user_data) {
    BaseType_t woken = pdFALSE;
    size_t count = event->num_symbols;
    xQueueSendFromISR(s_done_queue, &count, &woken);
    return woken == pdTRUE;
}

static void start_receive(void) {
    ESP_ERROR_CHECK(rmt_receive(s_chan, s_symbols, sizeof(s_symbols), &s_recv_cfg));
}

// Splits symbols into single durations. A duration of 0 marks the end.
static int flatten(size_t symbol_count) {
    int n = 0;
    for (size_t i = 0; i < symbol_count; i++) {
        if (s_symbols[i].duration0 == 0) break;
        s_pulses[n++] = s_symbols[i].duration0;
        if (s_symbols[i].duration1 == 0) break;
        s_pulses[n++] = s_symbols[i].duration1;
    }
    return n;
}

static bool near(int actual, int expected) {
    return actual > expected * 7 / 10 && actual < expected * 13 / 10;
}

static bool decode_frame(const int *pulses, int n, uint8_t *out_code) {
    if (n < 2 + 64 || !near(pulses[0], 3100) || !near(pulses[1], 1050)) return false;
    uint32_t bits = 0;
    for (int i = 0; i < 32; i++) {
        int space = pulses[3 + i * 2];
        if (near(space, 1600)) {
            bits |= 1u << i;
        } else if (!near(space, 530)) {
            return false;
        }
    }
    uint8_t code = bits & 0xFF, inverse = (bits >> 8) & 0xFF;
    if ((code ^ inverse) != 0xFF || (bits >> 16) != REMOTE_ID) return false;
    *out_code = code;
    return true;
}

void remote_init(void) {
    s_done_queue = xQueueCreate(1, sizeof(size_t));
    ESP_ERROR_CHECK(s_done_queue != NULL ? ESP_OK : ESP_ERR_NO_MEM);

    rmt_rx_channel_config_t chan_cfg = {
        .gpio_num = PIN_IR,
        .clk_src = RMT_CLK_SRC_DEFAULT,
        .resolution_hz = 1000 * 1000,  // 1 tick = 1 us
        .mem_block_symbols = MAX_SYMBOLS,
    };
    ESP_ERROR_CHECK(rmt_new_rx_channel(&chan_cfg, &s_chan));
    // Keeps the line quiet when the receiver is not connected.
    ESP_ERROR_CHECK(gpio_set_pull_mode(PIN_IR, GPIO_PULLUP_ONLY));

    rmt_rx_event_callbacks_t callbacks = {.on_recv_done = on_recv_done};
    ESP_ERROR_CHECK(rmt_rx_register_event_callbacks(s_chan, &callbacks, NULL));
    ESP_ERROR_CHECK(rmt_enable(s_chan));
    start_receive();
}

bool remote_poll(remote_button_t *out_button) {
    size_t symbol_count;
    if (xQueueReceive(s_done_queue, &symbol_count, 0) != pdTRUE) return false;

    int n = flatten(symbol_count);
    uint8_t code;
    // Fall back to the repeated frame if the first one is damaged.
    bool ok = decode_frame(s_pulses, n, &code) ||
              decode_frame(s_pulses + FRAME_PULSES, n - FRAME_PULSES, &code);
    start_receive();
    if (ok) *out_button = (remote_button_t)code;
    return ok;
}
