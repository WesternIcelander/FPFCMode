#pragma once

#include "ui.h"

// Command socket: TCP port CMD_PORT on the PS4. Send one command per line; each gets a
// one-line JSON reply. Commands run on the game's main thread while FPFC is on:
//
//   ui              list the visible clickable UI elements (ids are valid until the next listing)
//   click <id>      aim at element <id> from the last listing and click it
//   click <text>    click the first visible, interactable element whose label or name matches
//   ping
//
// Example: printf 'ui\n' | nc -q 2 <ps4-ip> 9888
#define CMD_PORT 9888

// Starts the listener thread. Call once, after the IL2CPP runtime is ready.
void cmd_start(void);

// Called every frame on the main thread (from the PSVRDeviceManager.Tick hook): runs pending
// commands. f->mouselook etc. are NULL when the FPFC camera control isn't running (gameplay).
void cmd_frame(const UiFrame *f);
