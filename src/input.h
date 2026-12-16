#pragma once

// Installs the hooks that map the DualShock 4 onto FPFC's mouse/keyboard inputs (src/input.c).
// Call from the IL2CPP ready callback. Returns the number of hooks that failed.
int input_install_hooks(void);
