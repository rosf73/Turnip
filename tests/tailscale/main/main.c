// Test: does Turnip reach the PC through Tailscale by itself, and is that fast
// enough for the voice? Run tests/tailscale/speed.py on the PC meanwhile.
//
// The first time, this shows a link: open it and log in to add Turnip to your
// tailnet. The keys stay in flash (NVS), so once is enough.
#include <errno.h>
#include <string.h>

#include "esp_err.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/sockets.h"
#include "microlink.h"
#include "net.h"

#define PORT 47810
#define NEED_DOWN 64  // KB/s: Turnip's voice, 16 bits at 32 kHz
#define NEED_UP 32    // KB/s: the microphone, 16 bits at 16 kHz
#define TEST_MS 8000
#define TALK_MS 20000
#define AHEAD_MS 500  // of voice the robot collects before it speaks (main/link.c)
#define PIECE 1024
#define PINGS 20
#define PAUSE_MS 20000  // between two rounds

static const char *TAG = "tailscale test";
static microlink_t *s_ml;
static uint8_t s_data[4096];

static int now_ms(void) {
    return esp_timer_get_time() / 1000;
}

// Opens a connection and says which test it is for. Returns -1 if that failed.
static int open_test(uint32_t address, char test) {
    int sock = socket(AF_INET, SOCK_STREAM, 0);
    if (sock < 0) return -1;
    struct timeval timeout = {.tv_sec = 5};
    setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
    int yes = 1;
    setsockopt(sock, IPPROTO_TCP, TCP_NODELAY, &yes, sizeof(yes));
    struct sockaddr_in to = {
        .sin_family = AF_INET, .sin_port = htons(PORT), .sin_addr.s_addr = htonl(address)};
    if (connect(sock, (struct sockaddr *)&to, sizeof(to)) != 0 || send(sock, &test, 1, 0) != 1) {
        close(sock);
        return -1;
    }
    return sock;
}

static void test_answer_time(uint32_t address) {
    int sock = open_test(address, 'P'), worst = 0, total = 0, count = 0;
    if (sock < 0) return;
    for (; count < PINGS; count++) {
        int start = now_ms();
        char byte = 'p';
        if (send(sock, &byte, 1, 0) != 1 || recv(sock, &byte, 1, 0) != 1) break;
        int took = now_ms() - start;
        total += took;
        if (took > worst) worst = took;
        vTaskDelay(pdMS_TO_TICKS(50));
    }
    close(sock);
    ESP_LOGI(TAG, "there and back: %d ms on average, %d ms at worst (%d of %d came back)",
             count ? total / count : 0, worst, count, PINGS);
}

static void test_down(uint32_t address) {
    int sock = open_test(address, 'D'), n, total = 0;
    if (sock < 0) return;
    int start = now_ms();
    while ((n = recv(sock, s_data, sizeof(s_data), 0)) > 0) total += n;
    int took = now_ms() - start;
    close(sock);
    ESP_LOGI(TAG, "PC to Turnip: %d KB/s (needs %d)", took ? total / took : 0, NEED_DOWN);
}

static void test_up(uint32_t address) {
    int sock = open_test(address, 'U'), total = 0;
    if (sock < 0) return;
    int start = now_ms();
    while (now_ms() - start < TEST_MS) {
        int n = send(sock, s_data, sizeof(s_data), 0);
        if (n <= 0) break;
        total += n;
    }
    // Only what has arrived counts: the PC answers with one byte at the end.
    shutdown(sock, SHUT_WR);
    char byte;
    bool arrived = recv(sock, &byte, 1, 0) == 1;
    int took = now_ms() - start;
    close(sock);
    ESP_LOGI(TAG, "Turnip to PC: %d KB/s (needs %d)%s", total / took, NEED_UP,
             arrived ? "" : " - broke off");
}

// Both at once and only as fast as in a conversation. What matters here is how
// long nothing comes: half a second of voice is collected in advance.
static void test_talk(uint32_t address) {
    int sock = open_test(address, 'B');
    if (sock < 0) return;
    int sent = 0, got = 0, pauses = 0, longest_down = 0, longest_up = 0;
    int start = now_ms(), last_down = start, last_up = start;
    bool ok = true;
    while (ok && now_ms() - start < TALK_MS) {
        int due = (now_ms() - start) * NEED_UP - sent;
        if (due > 0) {
            int n = send(sock, s_data, due < PIECE ? due : PIECE, MSG_DONTWAIT);
            if (n > 0) {
                sent += n;
                if (now_ms() - last_up > longest_up) longest_up = now_ms() - last_up;
                last_up = now_ms();
            } else if (errno != EAGAIN && errno != EWOULDBLOCK) {
                ok = false;
            }
        }
        int n = recv(sock, s_data, sizeof(s_data), MSG_DONTWAIT);
        if (n > 0) {
            got += n;
            int pause = now_ms() - last_down;
            if (pause > longest_down) longest_down = pause;
            if (pause > AHEAD_MS) pauses++;
            last_down = now_ms();
        } else if (n == 0 || (errno != EAGAIN && errno != EWOULDBLOCK)) {
            ok = false;
        }
        if (n <= 0) vTaskDelay(1);
    }
    int took = now_ms() - start;
    close(sock);
    ESP_LOGI(TAG, "like a conversation: %d KB/s down, %d KB/s up%s", got / took, sent / took,
             ok ? "" : " - broke off");
    ESP_LOGI(TAG, "  longest pause: %d ms down (%d over %d ms), %d ms up", longest_down, pauses,
             AHEAD_MS, longest_up);
}

// The PC is the one that answers on PORT, so that no address has to be set.
static bool find_pc(microlink_peer_info_t *out) {
    for (int i = 0; i < microlink_get_peer_count(s_ml); i++) {
        if (microlink_get_peer_info(s_ml, i, out) != ESP_OK || !out->online) continue;
        int sock = open_test(out->vpn_ip, 'H');
        if (sock < 0) continue;
        close(sock);
        return true;
    }
    return false;
}

static void show_login(void) {
    static char shown[MICROLINK_AUTH_URL_MAX], url[MICROLINK_AUTH_URL_MAX];
    if (microlink_get_auth_url(s_ml, url, sizeof(url)) != ESP_OK || !strcmp(url, shown)) return;
    strlcpy(shown, url, sizeof(shown));
    ESP_LOGW(TAG, "open this link and log in to add Turnip:");
    ESP_LOGW(TAG, "  %s", url);
}

static void test_task(void *arg) {
    int since = now_ms();
    bool was_connected = false;
    while (1) {
        if (!microlink_is_connected(s_ml)) {
            was_connected = false;
            show_login();
            vTaskDelay(pdMS_TO_TICKS(500));
            continue;
        }
        if (!was_connected) {
            was_connected = true;
            ESP_LOGI(TAG, "connected to Tailscale after %d s, %s", (now_ms() - since) / 1000,
                     net_place() == NET_HOME ? "at home" : "away from home");
        }
        microlink_peer_info_t pc;
        if (!find_pc(&pc)) {
            ESP_LOGW(TAG, "the PC does not answer - is tests/tailscale/speed.py running?");
            vTaskDelay(pdMS_TO_TICKS(3000));
            continue;
        }
        test_answer_time(pc.vpn_ip);
        test_down(pc.vpn_ip);
        test_up(pc.vpn_ip);
        test_talk(pc.vpn_ip);
        // The way there may have changed in the meantime.
        for (int i = 0; i < microlink_get_peer_count(s_ml); i++) {
            microlink_peer_info_t peer;
            if (microlink_get_peer_info(s_ml, i, &peer) == ESP_OK && peer.vpn_ip == pc.vpn_ip) {
                ESP_LOGI(TAG, "way to the PC: %s", peer.direct_path ? "direct" : "through a relay");
            }
        }
        ESP_LOGI(TAG, "internal memory: %d KB free, %d KB at worst",
                 (int)heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024,
                 (int)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL) / 1024);
        ESP_LOGI(TAG, "round over, the next one starts in %d s", PAUSE_MS / 1000);
        vTaskDelay(pdMS_TO_TICKS(PAUSE_MS));
    }
}

void app_main(void) {
    if (!net_start()) return;
    net_wait();
    microlink_config_t config = {
        .device_name = "turnip",
        .enable_derp = true,
        .enable_stun = true,
        .enable_disco = true,
    };
    s_ml = microlink_init(&config);
    ESP_ERROR_CHECK(s_ml ? ESP_OK : ESP_ERR_NO_MEM);
    ESP_ERROR_CHECK(microlink_start(s_ml));
    BaseType_t ok = xTaskCreate(test_task, "test", 6144, NULL, 5, NULL);
    ESP_ERROR_CHECK(ok == pdPASS ? ESP_OK : ESP_ERR_NO_MEM);
}
