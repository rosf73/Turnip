#include "link.h"

#include <errno.h>
#include <stdatomic.h>
#include <string.h>

#include "esp_err.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lwip/inet.h"
#include "lwip/sockets.h"
#include "net.h"
#include "tailnet.h"
#include "voice.h"
#include "volume.h"

#if __has_include("wifi_secrets.h")
#include "wifi_secrets.h"
#else
#include "wifi_secrets.example.h"
#endif

#define PORT 47800
#define HEADER 3        // type (1), length (2)
#define MAX_SEND 1024
#define MAX_RECEIVE 1024
#define LOST_AFTER_MS 5000
#define ALIVE_EVERY_MS 1000
#define RETRY_MS 2000
#define CONNECT_TIMEOUT_S 3
#define MAX_DEVICES 16
// How much of a sound must have arrived before it starts.
#define HOME_AHEAD_MS 100
#define AWAY_AHEAD_MS 800  // mobile networks pause now and then

static const char *TAG = "link";
static SemaphoreHandle_t s_send_lock;  // guards s_socket and s_out
static int s_socket = -1;
static uint8_t s_out[HEADER + MAX_SEND];
static atomic_bool s_connected;
static atomic_int s_state;
static QueueHandle_t s_tools;

static int64_t now_ms(void) {
    return esp_timer_get_time() / 1000;
}

static void set_timeout(int sock, int option, int ms) {
    struct timeval timeout = {.tv_sec = ms / 1000, .tv_usec = ms % 1000 * 1000};
    setsockopt(sock, SOL_SOCKET, option, &timeout, sizeof(timeout));
}

static bool send_message(char type, const void *data, size_t length) {
    if (length > MAX_SEND) return false;
    xSemaphoreTake(s_send_lock, portMAX_DELAY);
    bool ok = s_socket >= 0;
    if (ok) {
        s_out[0] = (uint8_t)type;
        s_out[1] = length & 0xFF;
        s_out[2] = length >> 8;
        if (length > 0) memcpy(s_out + HEADER, data, length);
        size_t sent = 0, total = HEADER + length;
        while (ok && sent < total) {
            int n = send(s_socket, s_out + sent, total - sent, 0);
            ok = n > 0;
            if (ok) sent += n;
        }
        // Half a message would confuse the PC: end this connection.
        if (!ok) shutdown(s_socket, SHUT_RDWR);
    }
    xSemaphoreGive(s_send_lock);
    return ok;
}

// Asks everyone on the home network who Turnip's brain is.
static bool find_server(struct sockaddr_in *out) {
    *out = (struct sockaddr_in){.sin_family = AF_INET, .sin_port = htons(PORT)};
    if (strlen(SERVER_ADDRESS) > 0) {
        return inet_aton(SERVER_ADDRESS, &out->sin_addr) != 0;
    }
    int sock = socket(AF_INET, SOCK_DGRAM, 0);
    if (sock < 0) return false;
    int yes = 1;
    setsockopt(sock, SOL_SOCKET, SO_BROADCAST, &yes, sizeof(yes));
    set_timeout(sock, SO_RCVTIMEO, 1000);

    struct sockaddr_in everyone = *out;
    everyone.sin_addr.s_addr = htonl(INADDR_BROADCAST);
    sendto(sock, "turnip?", 7, 0, (struct sockaddr *)&everyone, sizeof(everyone));
    char reply[16];
    struct sockaddr_in from;
    socklen_t from_size = sizeof(from);
    int n = recvfrom(sock, reply, sizeof(reply), 0, (struct sockaddr *)&from, &from_size);
    close(sock);
    if (n != 7 || memcmp(reply, "turnip!", 7) != 0) return false;
    out->sin_addr = from.sin_addr;
    return true;
}

static int open_connection(const struct sockaddr_in *server) {
    int sock = socket(AF_INET, SOCK_STREAM, 0);
    if (sock < 0) return -1;
    // Connect without blocking, to give up sooner than the network stack would.
    int flags = fcntl(sock, F_GETFL, 0);
    fcntl(sock, F_SETFL, flags | O_NONBLOCK);
    if (connect(sock, (const struct sockaddr *)server, sizeof(*server)) != 0) {
        fd_set writable;
        FD_ZERO(&writable);
        FD_SET(sock, &writable);
        struct timeval timeout = {.tv_sec = CONNECT_TIMEOUT_S};
        int error = 0;
        socklen_t size = sizeof(error);
        if (errno != EINPROGRESS || select(sock + 1, NULL, &writable, NULL, &timeout) != 1 ||
            getsockopt(sock, SOL_SOCKET, SO_ERROR, &error, &size) != 0 || error != 0) {
            close(sock);
            return -1;
        }
    }
    fcntl(sock, F_SETFL, flags);
    int yes = 1;
    setsockopt(sock, IPPROTO_TCP, TCP_NODELAY, &yes, sizeof(yes));
    set_timeout(sock, SO_RCVTIMEO, 200);
    set_timeout(sock, SO_SNDTIMEO, 2000);
    return sock;
}

// Returns a connection that may be to the PC, or -1.
static int find_way(struct sockaddr_in *server) {
    if (net_place() == NET_HOME) {
        return find_server(server) ? open_connection(server) : -1;
    }
    *server = (struct sockaddr_in){.sin_family = AF_INET, .sin_port = htons(PORT)};
    if (net_place() == NET_HOTSPOT) {
        // The phone may pass everything on by itself. It then also makes up for
        // what the mobile network loses, better than this chip can.
        server->sin_addr.s_addr = net_gateway();
        int sock = server->sin_addr.s_addr ? open_connection(server) : -1;
        if (sock >= 0) return sock;
    }
    tailnet_use();
    uint32_t devices[MAX_DEVICES];
    size_t count = tailnet_devices(devices, MAX_DEVICES);
    for (size_t i = 0; i < count; i++) {
        // Only the PC answers on this port.
        server->sin_addr.s_addr = devices[i];
        int sock = open_connection(server);
        if (sock >= 0) return sock;
    }
    return -1;
}

static void on_message(char type, const uint8_t *data, size_t length) {
    if (type == 'S' && length == 1) {
        link_state_t state = data[0] == 'w'   ? LINK_WAIT
                             : data[0] == 'l' ? LINK_LISTEN
                             : data[0] == 't' ? LINK_THINK
                             : data[0] == 's' ? LINK_SPEAK
                                              : LINK_IDLE;
        atomic_store(&s_state, state);
        atomic_store(&s_connected, true);  // its first message shows it is our PC
    } else if (type == 'V') {
        voice_write(data, length / sizeof(int16_t));
    } else if (type == 'E' && length == 1) {
        voice_end(data[0]);
    } else if (type == 'X') {
        voice_stop();
    } else if (type == 'F' && length > 0) {
        voice_farewell_add(data, length / sizeof(int16_t));
    } else if (type == 'F') {
        voice_farewell_ready();
    } else if (type == 'L' && length == 1) {
        volume_change(data[0] ? 1 : -1);
    } else if (type == 'O' && length <= sizeof(((link_tools_t *)0)->data)) {
        link_tools_t tools = {.length = length};
        memcpy(tools.data, data, length);
        xQueueOverwrite(s_tools, &tools);
    }
    // 'P' only shows that the PC is still there.
}

// Receives until the connection ends.
static void receive(int sock) {
    static uint8_t in[HEADER + MAX_RECEIVE];
    size_t have = 0;
    int64_t heard_ms = now_ms(), alive_ms = 0;
    while (now_ms() - heard_ms < LOST_AFTER_MS) {
        if (now_ms() - alive_ms >= ALIVE_EVERY_MS) {
            alive_ms = now_ms();
            if (!send_message('P', NULL, 0)) return;
        }
        int n = recv(sock, in + have, sizeof(in) - have, 0);
        if (n == 0 || (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK)) return;
        if (n < 0) continue;
        heard_ms = now_ms();
        have += n;
        while (have >= HEADER) {
            size_t length = in[1] | in[2] << 8;
            if (length > MAX_RECEIVE) return;  // not our PC
            if (have < HEADER + length) break;
            on_message((char)in[0], in + HEADER, length);
            have -= HEADER + length;
            memmove(in, in + HEADER + length, have);
        }
    }
}

static void link_task(void *arg) {
    while (1) {
        net_wait();
        struct sockaddr_in server;
        int sock = find_way(&server);
        if (sock >= 0) {
            xSemaphoreTake(s_send_lock, portMAX_DELAY);
            s_socket = sock;
            xSemaphoreGive(s_send_lock);
            ESP_LOGI(TAG, "connected to the PC at %s", inet_ntoa(server.sin_addr));

            voice_set_ahead(net_place() == NET_HOME ? HOME_AHEAD_MS : AWAY_AHEAD_MS);
            voice_farewell_clear();  // the PC sends it anew
            receive(sock);

            atomic_store(&s_connected, false);
            atomic_store(&s_state, LINK_IDLE);
            xSemaphoreTake(s_send_lock, portMAX_DELAY);
            s_socket = -1;
            close(sock);
            xSemaphoreGive(s_send_lock);
            ESP_LOGW(TAG, "lost the PC");
            voice_stop();
            if (!net_paused()) voice_farewell_play();  // not lost, only registering a Wi-Fi
        }
        vTaskDelay(pdMS_TO_TICKS(RETRY_MS));
    }
}

void link_start(void) {
    s_send_lock = xSemaphoreCreateMutex();
    s_tools = xQueueCreate(1, sizeof(link_tools_t));
    ESP_ERROR_CHECK(s_send_lock && s_tools ? ESP_OK : ESP_ERR_NO_MEM);
    xTaskCreate(link_task, "link", 6144, NULL, 5, NULL);
}

bool link_connected(void) {
    return atomic_load(&s_connected);
}

link_state_t link_state(void) {
    return atomic_load(&s_state);
}

bool link_take_tools(link_tools_t *out) {
    return s_tools != NULL && xQueueReceive(s_tools, out, 0) == pdTRUE;
}

void link_tools_mode(bool active) {
    uint8_t data = active;
    if (link_connected()) send_message('Q', &data, 1);
}

bool link_talk(void) {
    return link_connected() && send_message('T', NULL, 0);
}

void link_sound_ended(uint8_t number) {
    if (link_connected()) send_message('E', &number, 1);
}

void link_send_sound(const int16_t *samples, size_t count) {
    if (link_connected()) send_message('A', samples, count * sizeof(int16_t));
}
