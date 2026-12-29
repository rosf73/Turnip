#include "known_wifi.h"

#include <stdbool.h>
#include <string.h>

#include "esp_err.h"
#include "esp_log.h"
#include "nvs.h"

#if __has_include("wifi_secrets.h")
#include "wifi_secrets.h"
#else
#include "wifi_secrets.example.h"
#endif

#define STORAGE "known_wifi"
#define FROM_FILE 1

static const char *TAG = "known_wifi";

// Stored like this, not encrypted. An empty name ends the list.
static known_wifi_t s_saved[KNOWN_WIFI_SAVED];
static char s_home[33];
static known_wifi_t s_all[FROM_FILE + KNOWN_WIFI_SAVED];
static int s_count;

static bool same(const known_wifi_t *a, const char *name, const char *password) {
    return !strcmp(a->name, name) && !strcmp(a->password, password);
}

static void append(const char *name, const char *password) {
    if (strlen(name) == 0) return;
    for (int i = 0; i < s_count; i++) {
        if (same(&s_all[i], name, password)) return;
    }
    known_wifi_t *wifi = &s_all[s_count++];
    strlcpy(wifi->name, name, sizeof(wifi->name));
    strlcpy(wifi->password, password, sizeof(wifi->password));
}

static void list_those(bool at_home) {
    for (int i = 0; i < KNOWN_WIFI_SAVED; i++) {
        bool is_home = !strcmp(s_saved[i].name, s_home);
        if (is_home == at_home) append(s_saved[i].name, s_saved[i].password);
    }
    bool is_home = !strcmp(WIFI_SSID, s_home);
    if (is_home == at_home) append(WIFI_SSID, WIFI_PASSWORD);
}

static void list_all(void) {
    s_count = 0;
    list_those(true);
    list_those(false);
}

void known_wifi_load(void) {
    nvs_handle_t storage;
    if (nvs_open(STORAGE, NVS_READONLY, &storage) == ESP_OK) {
        size_t size = sizeof(s_saved);
        if (nvs_get_blob(storage, "list", s_saved, &size) != ESP_OK || size != sizeof(s_saved)) {
            memset(s_saved, 0, sizeof(s_saved));
        }
        size = sizeof(s_home);
        if (nvs_get_str(storage, "home", s_home, &size) != ESP_OK) s_home[0] = '\0';
        nvs_close(storage);
    }
    list_all();
}

static void save(void) {
    nvs_handle_t storage;
    esp_err_t err = nvs_open(STORAGE, NVS_READWRITE, &storage);
    if (err == ESP_OK) {
        err = nvs_set_blob(storage, "list", s_saved, sizeof(s_saved));
        if (err == ESP_OK) err = nvs_set_str(storage, "home", s_home);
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
    bool is_home = s_saved[old].name[0] != '\0' && !strcmp(s_saved[old].name, s_home);
    if (is_home && strcmp(s_saved[old].name, name) != 0) old--;
    memmove(&s_saved[1], &s_saved[0], old * sizeof(s_saved[0]));
    memset(&s_saved[0], 0, sizeof(s_saved[0]));
    strlcpy(s_saved[0].name, name, sizeof(s_saved[0].name));
    strlcpy(s_saved[0].password, password, sizeof(s_saved[0].password));
    save();
    list_all();
    for (int i = 0; i < s_count; i++) {
        if (same(&s_all[i], name, password)) return i;
    }
    return 0;
}

const char *known_wifi_home(void) {
    return s_home;
}

void known_wifi_set_home(const char *name) {
    if (!strcmp(s_home, name)) return;
    strlcpy(s_home, name, sizeof(s_home));
    save();
}
