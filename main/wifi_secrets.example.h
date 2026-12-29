// Optional: Wi-Fi networks are registered with a phone (wifi_setup.h). To put one
// into the program instead, copy this file to wifi_secrets.h and fill it in.
// wifi_secrets.h is never committed. The ESP32-S3 only supports 2.4 GHz Wi-Fi.
#pragma once

#define WIFI_SSID ""
#define WIFI_PASSWORD ""

// Address of the PC, e.g. "192.168.0.10". Leave it empty to find the PC on the
// home Wi-Fi automatically.
#define SERVER_ADDRESS ""
