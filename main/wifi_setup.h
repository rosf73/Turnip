// Registers a Wi-Fi network with a phone, over Bluetooth: Espressif's app
// "ESP BLE Provisioning" shows the networks around the robot and sends the
// password. Only who can read the number on the screen can do that. Works
// without the PC and without Wi-Fi.
//
// One of the tools in tools.c.
#pragma once

#include <stdbool.h>
#include <stdint.h>

// Turns Bluetooth on and the Wi-Fi over to the app until the tool ends.
void wifi_setup_start(void);

// Ends it early. A network that already worked stays registered.
void wifi_setup_stop(void);

bool wifi_setup_running(void);

// Call often while it runs; draws over the whole screen.
void wifi_setup_update(int64_t now_ms);

// Picture for the menu of tools, within 30 pixels of (cx, cy). Does not flush.
void wifi_setup_draw_icon(int cx, int cy);
