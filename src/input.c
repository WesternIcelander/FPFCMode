// Step 7: drive the built-in FPFC from the DualShock 4 (and the NetPad virtual pad).
//
// FPFC itself reads the mouse and keyboard only (FirstPersonFlyingController.Update on PC):
// legacy Input.GetKey for W/A/S/D/Space/Ctrl, MouseLook.LookRotation for Mouse.current.delta,
// and the menu pointer clicks with Input.GetMouseButton(0). A USB mouse works as is. The
// controller is mapped onto the same inputs:
//
//   left stick    move           (GetKey W/A/S/D)
//   L1 / R1       down / up      (GetKey LeftControl / Space)
//   right stick   look           (added to MouseLook's target rotations before the original)
//   R2            click/trigger  (GetMouseButton(0); VRController.triggerValue in mouse mode)
//   Options       pause/continue (PSVRHelper.GetMenuButton / GetMenuButtonDown; on PS4 only the
//                                 Move controllers' button pauses, so FPFC couldn't pause at all)
//   Circle        restart        (paused: icall Input::GetKeyDownInt R, PauseMenuManager's PC key)
//   Triangle      menu           (paused: GetKeyDownInt M)
//   (Square and Cross pause and continue natively: PSVRHelper reads them as the menu button)
//   D-pad up/down scroll         (PSVRHelper.GetAnyJoystickMaxAxis: HMUI.ScrollView scrolls from it
//                                 while hovered; the PS4 helper returns zero. Not the thumbstick:
//                                 that only feeds VRInputModule's scrollDelta, which lists ignore)
//
// The mouse wheel goes into the same hook, as on PC: there DevicelessVRHelper.GetAnyJoystickMaxAxis
// returns Input.GetAxis("Mouse ScrollWheel") on both axes. PS4 has no GetAxis icall, so it uses
// Input.mouseScrollDelta scaled by 0.1 (the default sensitivity of that input axis).
//
// Input.GetKey / GetMouseButton are engine icalls that IL2CPP inlines into callers (as with the
// PSVR setup dialog), so they are replaced at the icall level with il2cpp_add_internal_call,
// not hooked as managed methods. The replacements call Unity's original first.
//
// The pad is read once per frame (input_tick, from the PSVRDeviceManager.Tick hook, every scene) with scePadReadState, which doesn't
// consume anything from the game's own pad reads. LookRotation only runs while FPFC is on, so in
// VR (fpfc.ini enabled = auto with a headset) the pad is never read and every mapping is inert.
// Look speed and invert-Y come from fpfc.ini.

#include "input.h"

#include <math.h>
#include <stdbool.h>
#include <string.h>

#include <orbis/Pad.h>
#include <orbis/UserService.h>
#include <orbis/libkernel.h>

#include "bridge/hook.h"
#include "bridge/il2cpp_bridge.h"
#include "cmd.h"
#include "config.h"
#include "fpfc.h"
#include "log.h"

#define STICK_DEADZONE 0.2f // fraction of full deflection
#define MOVE_THRESHOLD 0.5f // stick deflection that counts as a key press
#define PAD_RETRY_US 1000000

// KeyCode values (UnityEngine.KeyCode)
#define KEY_SPACE 32
#define KEY_C 99
#define KEY_M 109
#define KEY_R 114
#define KEY_A 97
#define KEY_D 100
#define KEY_S 115
#define KEY_W 119
#define KEY_RIGHT_CONTROL 305
#define KEY_LEFT_CONTROL 306

typedef struct { float x, y, z, w; } Quat;
typedef struct { float x, y; } Vec2;

// MouseLook field offsets (patch 2.04 dump)
#define MOUSELOOK_CHARACTER_TARGET_ROT 0x30
#define MOUSELOOK_CAMERA_TARGET_ROT 0x40

typedef void (*LookRotation_fn)(void *self, void *character, void *camera, const MethodInfo *);
typedef bool (*IcallIntBool_fn)(int);
typedef Vec2 (*GetAxis_fn)(void *self, const MethodInfo *);

static LookRotation_fn orig_LookRotation;
static IcallIntBool_fn orig_GetKeyInt;      // icall UnityEngine.Input::GetKeyInt(UnityEngine.KeyCode)
static IcallIntBool_fn orig_GetMouseButton; // icall UnityEngine.Input::GetMouseButton(System.Int32)
static GetAxis_fn orig_GetAnyJoystickMaxAxis;
typedef bool (*GetBoolM_fn)(void *self, const MethodInfo *);
static GetBoolM_fn orig_GetMenuButton, orig_GetMenuButtonDown;
static IcallIntBool_fn orig_GetKeyDownInt; // icall UnityEngine.Input::GetKeyDownInt(UnityEngine.KeyCode)

// Injected by the command socket (input_inject_*), applied for one frame by input_tick.
static volatile int g_pending_key, g_pending_menu;
static int g_frame_key;         // KeyCode "pressed down" this frame, or 0
static bool g_frame_menu_down;  // menu button pressed down this frame
static uint64_t g_menu_hold_us; // menu button held until (for the delayed pause trigger)
typedef void (*GetScrollDelta_fn)(Vec2 *out);
static GetScrollDelta_fn icall_mouseScrollDelta; // UnityEngine.Input::get_mouseScrollDelta_Injected
#define MOUSE_SCROLL_SENSITIVITY 0.1f

static struct {
    int32_t handle;       // < 0: not open
    uint64_t next_try_us; // when to look for a pad handle again
    uint64_t last_frame_us;
    bool valid;
    uint32_t buttons;
    uint32_t prev_buttons; // last frame's, for button-down edges
    float lx, ly, rx, ry; // -1..1, y positive = stick pushed down
    uint8_t r2;
} g_pad = {.handle = -1};

static float stick_axis(uint8_t raw)
{
    float v = ((float)raw - 128.0f) / 127.0f;
    if (v > 1.0f) v = 1.0f;
    if (v < -1.0f) v = -1.0f;
    if (fabsf(v) < STICK_DEADZONE)
        return 0.0f;
    // rescale so the deadzone edge is 0
    return (v > 0 ? v - STICK_DEADZONE : v + STICK_DEADZONE) / (1.0f - STICK_DEADZONE);
}

static void pad_poll(void)
{
    uint64_t now = sceKernelGetProcessTime();
    if (g_pad.handle < 0) {
        g_pad.valid = false;
        if (now < g_pad.next_try_us)
            return;
        g_pad.next_try_us = now + PAD_RETRY_US;
        int32_t user = -1;
        if (sceUserServiceGetInitialUser(&user) != 0)
            return;
        int32_t h = scePadGetHandle(user, 0 /* standard */, 0);
        if (h < 0)
            return;
        g_pad.handle = h;
        LOG("input: pad handle %d for user 0x%x", h, user);
    }
    OrbisPadData d;
    memset(&d, 0, sizeof(d));
    int r = scePadReadState(g_pad.handle, &d);
    if (r != 0 || !d.connected) {
        if (g_pad.valid || r != 0)
            LOG("input: pad read failed (0x%x, connected=%d), looking for it again", r, d.connected);
        g_pad.handle = -1;
        g_pad.valid = false;
        return;
    }
    g_pad.valid = true;
    g_pad.prev_buttons = g_pad.buttons;
    g_pad.buttons = d.buttons;
    g_pad.lx = stick_axis(d.leftStick.x);
    g_pad.ly = stick_axis(d.leftStick.y);
    g_pad.rx = stick_axis(d.rightStick.x);
    g_pad.ry = stick_axis(d.rightStick.y);
    g_pad.r2 = d.analogButtons.r2;
}

static UiFrame g_look;     // the last MouseLook.LookRotation call (FPFC camera control)
static uint32_t g_look_tick; // ... and in which tick (input_tick count)
static uint32_t g_tick;      // PSVRDeviceManager.Tick frames seen while FPFC is on

bool input_look_frame(UiFrame *out)
{
    // Running if LookRotation ran this frame or the one before (counted in frames, not time, so
    // a long frame, e.g. while a level list reloads, doesn't look like the control stopped).
    bool fresh = g_look_tick && g_tick - g_look_tick <= 2;
    if (fresh)
        *out = g_look;
    else
        memset(out, 0, sizeof(*out));
    return fresh;
}

static bool pad_button(uint32_t mask) { return g_pad.valid && (g_pad.buttons & mask); }

static Quat quat_mul(Quat a, Quat b)
{
    Quat r = {
        a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
        a.w * b.y + a.y * b.w + a.z * b.x - a.x * b.z,
        a.w * b.z + a.z * b.w + a.x * b.y - a.y * b.x,
        a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z,
    };
    return r;
}

static void hook_LookRotation(void *self, void *character, void *camera, const MethodInfo *mi)
{
    // For the command socket (run from PSVRDeviceManager.Tick, every frame in every scene).
    g_look.mouselook = self;
    g_look.character = character;
    g_look.camera = camera;
    g_look_tick = g_tick ? g_tick : 1;
    uint64_t now = sceKernelGetProcessTime();
    float dt = g_pad.last_frame_us ? (float)(now - g_pad.last_frame_us) / 1e6f : 0.0f;
    g_pad.last_frame_us = now;
    if (dt > 0.1f)
        dt = 0.1f;

    if (g_pad.valid && (g_pad.rx != 0.0f || g_pad.ry != 0.0f) && dt > 0.0f) {
        const float deg2rad = 3.14159265f / 180.0f;
        float speed = g_config.look_speed * dt * deg2rad;
        float yaw = g_pad.rx * speed;   // right = turn right
        float pitch = g_pad.ry * speed; // stick down (y > 0) = look down
        if (g_config.invert_y)
            pitch = -pitch;
        Quat *character_rot = (Quat *)((uint8_t *)self + MOUSELOOK_CHARACTER_TARGET_ROT);
        Quat *camera_rot = (Quat *)((uint8_t *)self + MOUSELOOK_CAMERA_TARGET_ROT);
        // Same as MouseLook: character *= Euler(0, yaw, 0); camera *= Euler(pitch, 0, 0).
        Quat qy = {0.0f, sinf(yaw * 0.5f), 0.0f, cosf(yaw * 0.5f)};
        Quat qx = {sinf(pitch * 0.5f), 0.0f, 0.0f, cosf(pitch * 0.5f)};
        *character_rot = quat_mul(*character_rot, qy);
        *camera_rot = quat_mul(*camera_rot, qx);
    }
    orig_LookRotation(self, character, camera, mi); // adds the mouse, clamps pitch, applies
}

static bool icall_GetKeyInt(int key)
{
    if (orig_GetKeyInt(key))
        return true;
    if (!g_pad.valid)
        return false;
    switch (key) {
    case KEY_W: return g_pad.ly < -MOVE_THRESHOLD;
    case KEY_S: return g_pad.ly > MOVE_THRESHOLD;
    case KEY_A: return g_pad.lx < -MOVE_THRESHOLD;
    case KEY_D: return g_pad.lx > MOVE_THRESHOLD;
    case KEY_SPACE: return pad_button(ORBIS_PAD_BUTTON_R1);
    case KEY_LEFT_CONTROL:
    case KEY_RIGHT_CONTROL: return pad_button(ORBIS_PAD_BUTTON_L1);
    default: return false;
    }
}

static bool icall_GetMouseButton(int button)
{
    if (orig_GetMouseButton(button))
        return true;
    if (button == 0 && ui_click_pressed())
        return true;
    return button == 0 && g_pad.valid && (g_pad.r2 > 128 || (g_pad.buttons & ORBIS_PAD_BUTTON_R2));
}

static Vec2 add_dpad_scroll(Vec2 v)
{
    if (pad_button(ORBIS_PAD_BUTTON_UP))
        v.y += 1.0f;
    if (pad_button(ORBIS_PAD_BUTTON_DOWN))
        v.y -= 1.0f;
    return v;
}

static Vec2 add_mouse_scroll(Vec2 v)
{
    if (!icall_mouseScrollDelta)
        return v;
    Vec2 d = {0.0f, 0.0f};
    icall_mouseScrollDelta(&d);
    if (d.y != 0.0f) {
        static int logged;
        if (logged++ < 3)
            LOG("input: mouse wheel %.2f", d.y);
        v.x += d.y * MOUSE_SCROLL_SENSITIVITY;
        v.y += d.y * MOUSE_SCROLL_SENSITIVITY;
    }
    return v;
}

static Vec2 hook_GetAnyJoystickMaxAxis(void *self, const MethodInfo *mi)
{
    Vec2 v = orig_GetAnyJoystickMaxAxis(self, mi);
    if (!fpfc_active())
        return v;
    return add_mouse_scroll(add_dpad_scroll(v));
}

void input_tick(void)
{
    g_tick++;
    pad_poll();
    g_frame_key = __atomic_exchange_n(&g_pending_key, 0, __ATOMIC_ACQ_REL);
    g_frame_menu_down = __atomic_exchange_n(&g_pending_menu, 0, __ATOMIC_ACQ_REL) != 0;
    if (g_frame_menu_down)
        g_menu_hold_us = sceKernelGetProcessTime() + 1000000; // > the 0.75 s delayed trigger
}

void input_inject_key(int keycode) { __atomic_store_n(&g_pending_key, keycode, __ATOMIC_RELEASE); }
void input_inject_menu(void) { __atomic_store_n(&g_pending_menu, 1, __ATOMIC_RELEASE); }

static bool pad_pressed(uint32_t mask) // went down this frame
{
    return pad_button(mask) && !(g_pad.prev_buttons & mask);
}

static bool icall_GetKeyDownInt(int key)
{
    if (orig_GetKeyDownInt(key))
        return true;
    if (!fpfc_active())
        return false;
    if (g_frame_key && key == g_frame_key)
        return true;
    switch (key) {
    case KEY_R: return pad_pressed(ORBIS_PAD_BUTTON_CIRCLE);
    case KEY_M: return pad_pressed(ORBIS_PAD_BUTTON_TRIANGLE);
    default: return false;
    }
}

static bool menu_held(void)
{
    return g_menu_hold_us && sceKernelGetProcessTime() < g_menu_hold_us;
}

static bool hook_GetMenuButton(void *self, const MethodInfo *mi)
{
    bool r = orig_GetMenuButton(self, mi);
    // Once: log which Input Manager buttons PS4 pauses with (Input.GetButton on two string
    // literals, one per Move controller; static slots at dump 0x452BB78 / 0x452BB80, set up by
    // the original's first call).
    static bool logged;
    if (!logged) {
        logged = true;
        for (int i = 0; i < 2; i++) {
            Il2CppString *name = *(Il2CppString **)(il2cpp_module.base + 0x452BB78 + 8 * i);
            char buf[64];
            LOG("input: PSVRHelper.GetMenuButton reads Input.GetButton(\"%s\")",
                name ? bridge_string_ascii(name, buf, sizeof(buf)) : "(not initialised)");
        }
    }
    return r || (fpfc_active() && (pad_button(ORBIS_PAD_BUTTON_OPTIONS) || menu_held()));
}

static bool hook_GetMenuButtonDown(void *self, const MethodInfo *mi)
{
    if (orig_GetMenuButtonDown(self, mi))
        return true;
    return fpfc_active() && (pad_pressed(ORBIS_PAD_BUTTON_OPTIONS) || g_frame_menu_down);
}

// Swap an engine icall for `replacement`, keeping Unity's implementation in *original.
static bool replace_icall(const char *name, void *replacement, void **original)
{
    void *orig = il2cpp.resolve_icall ? il2cpp.resolve_icall(name) : NULL;
    if (!orig || !il2cpp.add_internal_call) {
        LOG("icall %s: not found", name);
        return false;
    }
    *original = orig;
    il2cpp.add_internal_call(name, replacement);
    bool ok = il2cpp.resolve_icall(name) == replacement;
    LOG("icall %s: %p -> %p%s", name, orig, replacement, ok ? "" : " (FAILED)");
    return ok;
}

static uintptr_t mptr(const MethodInfo *m) { return m ? (uintptr_t)m->methodPointer : 0; }

int input_install_hooks(void)
{
    int failed = 0;
    const MethodInfo *look = bridge_find_method("Main", "", "MouseLook", "LookRotation", 2);

    if (!hook_install("MouseLook.LookRotation", mptr(look), (void *)hook_LookRotation, (void **)&orig_LookRotation))
        failed++;
    if (!replace_icall("UnityEngine.Input::GetKeyInt(UnityEngine.KeyCode)", (void *)icall_GetKeyInt,
                       (void **)&orig_GetKeyInt))
        failed++;
    if (!replace_icall("UnityEngine.Input::GetKeyDownInt(UnityEngine.KeyCode)", (void *)icall_GetKeyDownInt,
                       (void **)&orig_GetKeyDownInt))
        failed++;
    if (!replace_icall("UnityEngine.Input::GetMouseButton(System.Int32)", (void *)icall_GetMouseButton,
                       (void **)&orig_GetMouseButton))
        failed++;
    const MethodInfo *axis = bridge_find_method("HMLib", "", "PSVRHelper", "GetAnyJoystickMaxAxis", 0);
    if (!hook_install("PSVRHelper.GetAnyJoystickMaxAxis", mptr(axis), (void *)hook_GetAnyJoystickMaxAxis,
                      (void **)&orig_GetAnyJoystickMaxAxis))
        failed++;
    const MethodInfo *menu = bridge_find_method("HMLib", "", "PSVRHelper", "GetMenuButton", 0);
    const MethodInfo *menu_down = bridge_find_method("HMLib", "", "PSVRHelper", "GetMenuButtonDown", 0);
    if (!hook_install("PSVRHelper.GetMenuButton", mptr(menu), (void *)hook_GetMenuButton, (void **)&orig_GetMenuButton))
        failed++;
    if (!hook_install("PSVRHelper.GetMenuButtonDown", mptr(menu_down), (void *)hook_GetMenuButtonDown,
                      (void **)&orig_GetMenuButtonDown))
        failed++;
    icall_mouseScrollDelta = (GetScrollDelta_fn)il2cpp.resolve_icall(
        "UnityEngine.Input::get_mouseScrollDelta_Injected(UnityEngine.Vector2&)");
    LOG("icall Input::get_mouseScrollDelta_Injected at %p", (void *)icall_mouseScrollDelta);
    if (!icall_mouseScrollDelta)
        failed++;
    LOG("input hooks installed, %d failed", failed);
    return failed;
}
