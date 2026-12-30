// Wi-Fi: connects to whichever of the networks in known_wifi.h is there.
#pragma once

#include <stdbool.h>
#include <stdint.h>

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

// Home is the Wi-Fi where the PC was found the last time.
bool net_at_home(void);
// Whether to look for the PC on this Wi-Fi: at home, on one that was just
// registered, and everywhere while no home is known. Not on others, where a
// stranger could answer in place of the PC.
bool net_may_be_home(void);
// Call when the PC was found on this Wi-Fi.
void net_found_home(void);

// Call often while nobody talks with Turnip. On another Wi-Fi it looks now and then
// whether the one at home is in range and goes there. Looking takes the Wi-Fi
// about 2 seconds, in which little sound gets through.
void net_look_for_home(int64_t now_ms);
// Returns true once after such a move: the connection to the PC ended on purpose.
bool net_take_moved(void);

// Counts the connections so far, to notice a new one.
uint32_t net_session(void);
