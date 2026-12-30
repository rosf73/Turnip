// Shows whether the other end of a new connection is our PC: both have the same
// key (link.key, made by the first build or by pc/server.py). pc/server.py
// describes how they check it.
#pragma once

#include <stdbool.h>

// Call before anything else is sent. Takes a few seconds at most.
bool pair_check(int sock);
