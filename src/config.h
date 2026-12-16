#pragma once

#include <stdbool.h>

// Settings from /data/beatsaber/fpfc.ini, read once at plugin load. A missing file or key keeps
// the default. Format: "key = value" lines; '#' or ';' starts a comment.
//
//   enabled    = auto   # on | off | auto
//   look_speed = 120    # right-stick look, degrees per second at full deflection
//   move_speed = 1.0    # multiplier on FPFC's own move speed
//   invert_y   = off    # on: right stick up looks down

typedef enum {
    FPFC_MODE_OFF,  // plugin does nothing: the game runs in VR as usual
    FPFC_MODE_ON,   // always FPFC; the "Connect PlayStation VR" dialog is skipped
    FPFC_MODE_AUTO, // headset connected: VR. Otherwise the game asks for one, and pressing
                    // Circle (cancel) in that dialog turns FPFC on for the session
} FpfcMode;

typedef struct {
    FpfcMode enabled;
    float look_speed;
    float move_speed;
    bool invert_y;
} FpfcConfig;

extern FpfcConfig g_config;

#define CONFIG_PATH "/data/beatsaber/fpfc.ini"

void config_load(void);
const char *config_mode_name(FpfcMode mode);
