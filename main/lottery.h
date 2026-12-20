// Lottery draw on the screen: seven balls (six and a bonus) roll in one by
// one, show their number and line up along the top.
//
// One of the tools in tools.c.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define LOTTERY_BALLS 7

// Starts a new draw. numbers: LOTTERY_BALLS different numbers from 1 to 45 in
// the order they come out, the bonus last. With NULL the robot draws them.
void lottery_start(const uint8_t *numbers);

// Ends the draw early. Nothing happens if there is none.
void lottery_stop(void);

bool lottery_running(void);

// Call often while it runs; draws the next picture over the whole screen.
void lottery_update(int64_t now_ms);

// Picture for the menu of tools, within 30 pixels of (cx, cy). Does not flush.
void lottery_draw_icon(int cx, int cy);
