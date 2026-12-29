// How loud Turnip speaks: 0 (quiet, but not silent) to VOLUME_LOUDEST. Kept when
// the power is off.
#pragma once

#define VOLUME_LOUDEST 10

// Call once, after voice_init() and net_start(), which prepares the storage.
void volume_init(void);

// Moves by step, 1 or -1, and says so, also without the PC. May be called from
// any task.
void volume_change(int step);
