// The Wi-Fi networks that Turnip may use, in the order they are tried: the one at
// home, those registered with a phone (wifi_setup.h), newest first, and the
// others in wifi_secrets.h.
#pragma once

#include "net.h"

typedef struct {
    net_place_t place;
    char name[33], password[65];
} known_wifi_t;

// Call once, when the storage (NVS) is ready.
void known_wifi_load(void);

int known_wifi_count(void);

// index: 0 to known_wifi_count() - 1
const known_wifi_t *known_wifi(int index);

// Registers a network, also for after a restart. The same name gets the new
// password; with more than KNOWN_WIFI_SAVED the oldest is forgotten. Changes the
// order, so nothing may be using the list meanwhile. Returns the index.
#define KNOWN_WIFI_SAVED 5
int known_wifi_add(const char *name, const char *password);
