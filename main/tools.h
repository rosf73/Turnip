// Quick tool mode: a 2x2 menu of tools, used with the remote instead of the
// face. The opposite is friend mode, the face and the conversations.
//   arrows: move the focus, path button: start the tool, mouse button: leave
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "remote.h"

// Shows the menu with the first tool focused.
void tools_enter(void);

// Enters the mode the way the PC asks for it. An empty request shows the menu.
// Otherwise its first byte names a tool (see tools.c), which starts at once, and
// the rest is for that tool. The mode ends together with that tool.
void tools_open(const uint8_t *request, size_t length);

bool tools_active(void);

// Handles every button while the mode is active. May leave the mode, which
// also ends a running tool.
void tools_button(remote_button_t button);

// Call often while the mode is active; draws over the whole screen. May leave the
// mode, when a tool that tools_open() started has ended.
void tools_update(int64_t now_ms);
