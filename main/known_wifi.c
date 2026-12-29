#include "known_wifi.h"

#include <string.h>

#include "esp_err.h"
#include "esp_log.h"
#include "nvs.h"

#if __has_include("wifi_secrets.h")
#include "wifi_secrets.h"
#else
#include "wifi_secrets.example.h"
#endif

// Older copies of wifi_secrets.h do not have these.
#ifndef AWAY_SSID
#define AWAY_SSID ""
#define AWAY_PASSWORD ""
#endif
#ifndef SUB_SSID_1
#define SUB_SSID_1 ""
#define SUB_PASSWORD_1 ""
#endif

#define STORAGE "known_wifi"
#define FROM_FILE 3

static const char *TAG = "known_wifi";

// Stored like this, not encrypted.
typedef struct {
    char name[33], password[65];
} saved_t;

static saved_t s_saved[KNOWN_WIFI_SAVED];  // an empty name ends the list
static known_wifi_t s_all[FROM_FILE + KNOWN_WIFI_SAVED];
static int s_count;

static void append(net_place_t place, const char *name, const char *password) {
    if (strlen(name) == 0) return;
    known_wifi_t *wifi = &s_all[s_count++];
    wifi->place = place;
    strlcpy(wifi->name, name, sizeof(wifi->name));
    strlcpy(wifi->password, password, sizeof(wifi->password));
}

static void list_all(void) {
    s_count = 0;
    append(NET_HOME, WIFI_SSID, WIFI_PASSWORD);
    for (int i = 0; i < KNOWN_WIFI_SAVED; i++) {
        const char *name = s_saved[i].name;
        // One from the file may be registered again, with a new password.
        net_place_t place = !strcmp(name, WIFI_SSID)   ? NET_HOME
                            : !strcmp(name, AWAY_SSID) ? NET_HOTSPOT
                                                       : NET_SUB;
        append(place, name, s_saved[i].password);
    }
    append(NET_SUB, SUB_SSID_1, SUB_PASSWORD_1);
    append(NET_HOTSPOT, AWAY_SSID, AWAY_PASSWORD);
}

void known_wifi_load(void) {
    nvs_handle_t storage;
    if (nvs_open(STORAGE, NVS_READONLY, &storage) == ESP_OK) {
        size_t size = sizeof(s_saved);
        if (nvs_get_blob(storage, "list", s_saved, &size) != ESP_OK || size != sizeof(s_saved)) {
            memset(s_saved, 0, sizeof(s_saved));
        }
        nvs_close(storage);
    }
    list_all();
}

static void save(void) {
    nvs_handle_t storage;
    esp_err_t err = nvs_open(STORAGE, NVS_READWRITE, &storage);
    if (err == ESP_OK) {
        err = nvs_set_blob(storage, "list", s_saved, sizeof(s_saved));
        if (err == ESP_OK) err = nvs_commit(storage);
        nvs_close(storage);
    }
    if (err != ESP_OK) ESP_LOGE(TAG, "not saved: %s", esp_err_to_name(err));
}

int known_wifi_count(void) {
    return s_count;
}

const known_wifi_t *known_wifi(int index) {
    return &s_all[index];
}

int known_wifi_add(const char *name, const char *password) {
    int old = 0;  // the place that becomes free
    while (old < KNOWN_WIFI_SAVED - 1 && strcmp(s_saved[old].name, name) != 0) old++;
    memmove(&s_saved[1], &s_saved[0], old * sizeof(s_saved[0]));
    memset(&s_saved[0], 0, sizeof(s_saved[0]));
    strlcpy(s_saved[0].name, name, sizeof(s_saved[0].name));
    strlcpy(s_saved[0].password, password, sizeof(s_saved[0].password));
    save();
    list_all();
    for (int i = 0; i < s_count; i++) {
        if (!strcmp(s_all[i].name, name) && !strcmp(s_all[i].password, password)) return i;
    }
    return 0;
}
