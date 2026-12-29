// Wi-Fi: connects to whichever of the networks in known_wifi.h is there.
#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    NET_HOME,     // the PC is on the same network
    NET_SUB,      // anywhere else, such as at work
    NET_HOTSPOT,  // of a phone, which may pass everything on to the PC
} net_place_t;

// Starts connecting in the background and keeps trying. Without any known
// network Turnip stays offline.
void net_start(void);

// Leaves the Wi-Fi to wifi_setup.c, which gets the name and password of a new
// network from a phone and tries it.
void net_pause(void);
bool net_paused(void);
// Goes on with the new network, or as before if name is NULL.
void net_resume(const char *name, const char *password);

// Waits until there is an IP address.
void net_wait(void);

// Which Wi-Fi this is, or which one is being tried.
net_place_t net_place(void);

// Counts the connections so far, to notice a new one.
uint32_t net_session(void);

// Address of the router, or of the phone, in network byte order. 0 if unknown.
uint32_t net_gateway(void);
