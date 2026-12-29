// Wi-Fi: the one at home, or else another one, such as at work, or the hotspot
// of a phone. The names and passwords are in wifi_secrets.h.
#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    NET_HOME,
    NET_SUB,
    NET_HOTSPOT,
} net_place_t;

// Starts connecting in the background and keeps trying. Returns false if
// wifi_secrets.h is missing or empty; Turnip then stays offline.
bool net_start(void);

// Waits until there is an IP address.
void net_wait(void);

// Which Wi-Fi this is, or which one is being tried.
net_place_t net_place(void);

// Counts the connections so far, to notice a new one.
uint32_t net_session(void);

// Address of the router, or of the phone, in network byte order. 0 if unknown.
uint32_t net_gateway(void);
