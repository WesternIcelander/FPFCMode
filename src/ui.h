#pragma once

#include <stdbool.h>
#include <stddef.h>

// Lists the clickable UI elements and clicks them for the command socket (src/cmd.c).
// Everything here runs on the game's main thread, once per frame while FPFC is on.

// What the per-frame hook (MouseLook.LookRotation) passes in.
typedef struct {
    void *mouselook; // MouseLook instance
    void *character; // Transform the yaw applies to
    void *camera;    // Transform of the FPFC camera (the pitch applies to it)
} UiFrame;

typedef struct {
    char *buf;
    size_t cap, len;
} UiOut;

// Starts a command (one line from the socket). Writes a one-line JSON reply into *out.
// Returns true if the command needs more frames: call ui_step every frame until it returns false.
bool ui_start(const char *line, const UiFrame *f, UiOut *out);
bool ui_step(const UiFrame *f, UiOut *out);

// In a level (no FPFC look control), moves each new gameplay camera to the player's head so the
// pause menu is in view. Call every frame on the main thread.
void ui_place_level_camera(const UiFrame *f);

// True while a click is holding the (virtual) left mouse button down.
bool ui_click_pressed(void);
