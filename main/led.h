// Onboard RGB LED.
#pragma once

#include <stdint.h>

void led_init(void);

// Steady dim blue.
void led_show_awake(void);

// Steady dim green: the microphone is sending what it hears to the PC.
void led_show_listening(void);

// Faint blue that slowly breathes in and out. now_ms: any running clock.
void led_show_sleep(int64_t now_ms);
