#pragma once

// Installs the hooks that map the DualShock 4 onto FPFC's mouse/keyboard inputs (src/input.c).
// Call from the IL2CPP ready callback. Returns the number of hooks that failed.
int input_install_hooks(void);

#include <stdbool.h>
#include "ui.h"

// The FPFC look state from the last MouseLook.LookRotation call, if that was in the last 200 ms
// (it only runs while the FPFC camera is active: menus, not gameplay). Otherwise zeroes, false.
bool input_look_frame(UiFrame *out);

// Reads the pad. Call once per frame on the main thread, in every scene (PSVRDeviceManager.Tick).
void input_tick(void);

// Command socket: press a key (UnityEngine.KeyCode; Input.GetKeyDown sees it for one frame), or
// the menu (pause) button (GetMenuButtonDown for one frame, GetMenuButton held for 1 s).
void input_inject_key(int keycode);
void input_inject_menu(void);
