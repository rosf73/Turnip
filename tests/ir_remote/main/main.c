// Turnip module test: infrared remote
//
// Prints one log entry per signal from the original robot's IR receiver.
// Press every button on the remote and write down what it prints.
//
// Wiring (power OFF while wiring):
//   red (+)    -> 3V3 (not 5V: the signal wire would carry 5V too)
//   black (-)  -> GND
//   white (IN) -> GPIO15
//
// Output:
//   NEC      the common protocol; addr = remote, cmd = button
//   REPEAT   the same button is being held down
//   OTHER    another protocol; id is the same each time for one button
//   NOISE    too short to be a button

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#include "driver/gpio.h"
#include "driver/rmt_rx.h"
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

#define PIN_IR GPIO_NUM_15

#define MAX_SYMBOLS 192  // all four 48-symbol receive blocks of the ESP32-S3
#define MAX_PULSES (MAX_SYMBOLS * 2)
#define MIN_PULSES 8

static QueueHandle_t s_done_queue;
static rmt_symbol_word_t s_symbols[MAX_SYMBOLS];
static int s_pulses[MAX_PULSES];  // microseconds: mark, space, mark, ...

static bool on_recv_done(rmt_channel_handle_t chan, const rmt_rx_done_event_data_t *event,
                         void *user_data) {
    BaseType_t woken = pdFALSE;
    size_t count = event->num_symbols;
    xQueueSendFromISR(s_done_queue, &count, &woken);
    return woken == pdTRUE;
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

static bool is_nec_repeat(int n) {
    return n == 3 && near(s_pulses[0], 9000) && near(s_pulses[1], 2250);
}

// NEC: 9 ms mark, 4.5 ms space, 32 bits (least significant first), end mark.
static bool decode_nec(int n, uint32_t *out_bits) {
    if (n != 67 || !near(s_pulses[0], 9000) || !near(s_pulses[1], 4500)) return false;
    uint32_t bits = 0;
    for (int i = 0; i < 32; i++) {
        int space = s_pulses[3 + i * 2];
        if (near(space, 1690)) {
            bits |= 1u << i;
        } else if (!near(space, 560)) {
            return false;
        }
    }
    *out_bits = bits;
    return true;
}

// Protocol-independent id: hashes whether each duration is shorter than,
// about equal to, or longer than the previous one of the same kind.
static uint32_t fingerprint(int n) {
    uint32_t hash = 2166136261u;
    for (int i = 0; i + 2 < n; i++) {
        int a = s_pulses[i], b = s_pulses[i + 2];
        uint32_t step = b * 10 < a * 7 ? 0 : (a * 10 < b * 7 ? 2 : 1);
        hash = (hash ^ step) * 16777619u;
    }
    return hash;
}

static void print_signal(int number, int n) {
    uint32_t bits;
    if (is_nec_repeat(n)) {
        printf("#%d REPEAT\n", number);
        return;
    }
    if (decode_nec(n, &bits)) {
        unsigned addr = bits & 0xFFFF;
        unsigned cmd = (bits >> 16) & 0xFF, inverse = bits >> 24;
        // The second address byte is either the inverse of the first or
        // part of a 16-bit address.
        if (((addr ^ (addr >> 8)) & 0xFF) == 0xFF) addr &= 0xFF;
        printf("#%d NEC    addr 0x%02X  cmd 0x%02X%s\n", number, addr, cmd,
               (cmd ^ inverse) == 0xFF ? "" : "  (check byte mismatch)");
        return;
    }
    if (n < MIN_PULSES) {
        printf("#%d NOISE  %d pulses\n", number, n);
        return;
    }
    printf("#%d OTHER  id 0x%08lX  %d pulses\n   us:", number,
           (unsigned long)fingerprint(n), n);
    for (int i = 0; i < n; i++) printf(" %d", s_pulses[i]);
    printf("\n");
}

void app_main(void) {
    s_done_queue = xQueueCreate(1, sizeof(size_t));
    if (s_done_queue == NULL) {
        printf("queue allocation failed\n");
        return;
    }

    rmt_rx_channel_config_t chan_cfg = {
        .gpio_num = PIN_IR,
        .clk_src = RMT_CLK_SRC_DEFAULT,
        .resolution_hz = 1000 * 1000,  // 1 tick = 1 us
        .mem_block_symbols = MAX_SYMBOLS,
    };
    rmt_channel_handle_t chan = NULL;
    ESP_ERROR_CHECK(rmt_new_rx_channel(&chan_cfg, &chan));
    // Keeps the line quiet when the receiver is not connected.
    ESP_ERROR_CHECK(gpio_set_pull_mode(PIN_IR, GPIO_PULLUP_ONLY));

    rmt_rx_event_callbacks_t callbacks = {.on_recv_done = on_recv_done};
    ESP_ERROR_CHECK(rmt_rx_register_event_callbacks(chan, &callbacks, NULL));
    ESP_ERROR_CHECK(rmt_enable(chan));

    vTaskDelay(pdMS_TO_TICKS(100));
    int idle = gpio_get_level(PIN_IR);
    printf("\nTurnip IR remote test on GPIO%d\n", PIN_IR);
    printf("idle level %d%s\n", idle,
           idle ? " (ok)" : " - expected 1, check + and - wiring");
    printf("point the remote at the receiver and press a button\n");

    rmt_receive_config_t recv_cfg = {
        .signal_range_min_ns = 1250,               // shorter = glitch
        .signal_range_max_ns = 15 * 1000 * 1000,  // longer = end of signal
    };
    for (int number = 1;; number++) {
        size_t symbol_count = 0;
        ESP_ERROR_CHECK(rmt_receive(chan, s_symbols, sizeof(s_symbols), &recv_cfg));
        xQueueReceive(s_done_queue, &symbol_count, portMAX_DELAY);
        print_signal(number, flatten(symbol_count));
    }
}
