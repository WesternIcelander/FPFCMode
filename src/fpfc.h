#pragma once

// Installs the hooks that switch on the game's built-in FPFC. Call once the IL2CPP
// runtime is ready, as early as possible. Returns the number of hooks that failed.
int fpfc_install_hooks(void);

#include <stdbool.h>

// True once FPFC is on for this session (see fpfc.ini `enabled`).
bool fpfc_active(void);
