// Step 5: switch on the game's built-in FPFC (see PLAN.md "Chosen approach").
//
// fpfc.ini's `enabled` (src/config.h) decides when: off installs nothing; on does everything
// below from launch; auto leaves the "Connect PlayStation VR" dialog alone and turns FPFC on
// only if the player cancels it (no headset), see "auto mode" below.
//
// 1. CommandLineParser.GetCommandLineArgs() gets "fpfc" appended, as the PC launch option would
//    (called ~8.8 s after launch). On PS4 that option turns FPFC on, skips the health warning,
//    and makes PSVRDeviceManager skip its headset requirement (_debugSkipHmdRequirement).
// 2. FirstPersonFlyingControllerEnableHandler.InstallDependencies is wrapped as a fallback: if the
//    option somehow didn't enable FPFC, it is forced on after the original runs.
// 4. The system "Connect PlayStation VR" dialog never opens: its engine icall is replaced and the
//    game is told the player pressed Cancel. With "fpfc" set, PSVRDeviceManager then carries on
//    without a headset (see "The \"Connect PlayStation VR\" dialog" below).
// 3. FirstPersonFlyingController.OnEnable is wrapped: once FPFC is on, the PSVR loader is told
//    DisableVRAndEnable2DReprojection(). FPFC fixes the camera but XR keeps running, so PSVR's
//    reprojection warped every other output frame by the headset motion (visible on the TV).
//    In 2D mode the TV gets a plain mono picture and the headset shows a floating screen.

#include "fpfc.h"

#include <stdbool.h>
#include <string.h>

#include "bridge/hook.h"
#include "cmd.h"
#include "config.h"
#include "input.h"
#include "bridge/il2cpp_bridge.h"
#include "log.h"

#define FPFC_ARG "fpfc"

typedef Il2CppArray *(*GetArgs_fn)(const MethodInfo *);
// BGLib.DotnetExtension.CommandLine.CommandLineParserResult is a 24-byte struct, so IL2CPP passes it
// by value, on the stack (SysV: >16 bytes goes in memory), not as a pointer.
typedef struct CommandLineParserResult {
    void *applicationPath;     // string
    void *_parsed;             // IReadOnlyDictionary<ArgumentOption, string>
    void *unexpectedArguments; // IReadOnlyList<string>
} CommandLineParserResult;
_Static_assert(sizeof(CommandLineParserResult) == 24, "layout");

typedef void (*InstallDeps_fn)(void *self, CommandLineParserResult result, const MethodInfo *);
typedef bool (*GetBool_fn)(void *self, const MethodInfo *);
typedef void (*SetBool_fn)(void *self, bool value, const MethodInfo *);
typedef void (*OnEnable_fn)(void *self, const MethodInfo *);

static GetArgs_fn orig_GetCommandLineArgs;
static InstallDeps_fn orig_InstallDependencies;
static OnEnable_fn orig_OnEnable;

typedef void *(*GetStatic_fn)(const MethodInfo *);
typedef void *(*GetObj_fn)(void *self, const MethodInfo *);
static GetBool_fn orig_EnableVR;
static const MethodInfo *g_xr_instance;   // XRGeneralSettings.get_Instance (static)
static const MethodInfo *g_xr_manager;    // XRGeneralSettings.get_Manager
static const MethodInfo *g_xr_loader;     // XRManagerSettings.get_activeLoader
static const MethodInfo *g_disable_vr;    // PSVRLoader.DisableVRAndEnable2DReprojection

// FPFC is on for this session. Set at launch (enabled = on) or when the player cancels the
// headset dialog (enabled = auto). Read by every hook; never cleared.
static volatile int g_active;
static void *g_psvr_device_manager; // PSVRDeviceManager, seen in Tick
#define PSVRDM_DEBUG_SKIP_HMD_REQUIREMENT 0x4A
#define FPFC_MOVE_SENSITIVITY 0x20 // FirstPersonFlyingController._moveSensitivity

bool fpfc_active(void) { return g_active; }

static Il2CppClass *g_string_class;
static const MethodInfo *g_get_enabled; // FirstPersonFlyingControllerEnableHandler.get_flyingControllerEnabled
static const MethodInfo *g_set_enabled; // ...set_flyingControllerEnabled

static bool str_equals_ascii(Il2CppString *s, const char *ascii)
{
    char buf[64];
    return s && strcmp(bridge_string_ascii(s, buf, sizeof(buf)), ascii) == 0;
}

static Il2CppArray *hook_GetCommandLineArgs(const MethodInfo *mi)
{
    Il2CppArray *args = orig_GetCommandLineArgs(mi);
    uintptr_t n = args ? il2cpp.array_length(args) : 0;

    static int calls;
    bool log_it = calls++ < 3;
    if (log_it) {
        LOG("GetCommandLineArgs call %d: %lu original arg(s)", calls, (unsigned long)n);
        for (uintptr_t i = 0; i < n && i < 8; i++) {
            char buf[128];
            LOG("  arg[%lu] = \"%s\"", (unsigned long)i,
                bridge_string_ascii((Il2CppString *)bridge_array_data(args)[i], buf, sizeof(buf)));
        }
    }

    if (!g_active) {
        if (log_it)
            LOG("  FPFC not on (yet), not adding \"" FPFC_ARG "\"");
        return args;
    }
    for (uintptr_t i = 0; i < n; i++)
        if (str_equals_ascii((Il2CppString *)bridge_array_data(args)[i], FPFC_ARG))
            return args;

    if (!g_string_class) {
        LOG("System.String class missing, can't add \"" FPFC_ARG "\"");
        return args;
    }
    Il2CppArray *out = il2cpp.array_new(g_string_class, n + 1);
    if (!out)
        return args;
    for (uintptr_t i = 0; i < n; i++)
        bridge_array_set_ref(out, i, bridge_array_data(args)[i]);
    bridge_array_set_ref(out, n, il2cpp.string_new(FPFC_ARG));
    if (log_it)
        LOG("  -> returning %lu arg(s) with \"" FPFC_ARG "\" appended", (unsigned long)(n + 1));
    return out;
}

static void hook_InstallDependencies(void *self, CommandLineParserResult result, const MethodInfo *mi)
{
    LOG("InstallDependencies(%p) entered, applicationPath=%p parsed=%p", self, result.applicationPath, result._parsed);
    orig_InstallDependencies(self, result, mi);
    bool enabled = g_get_enabled ? ((GetBool_fn)g_get_enabled->methodPointer)(self, g_get_enabled) : false;
    LOG("FirstPersonFlyingControllerEnableHandler.InstallDependencies(%p): flyingControllerEnabled=%d", self,
        enabled);
    if (!enabled && g_active && g_set_enabled) {
        LOG("  FPFC flag didn't take, forcing flyingControllerEnabled = true");
        ((SetBool_fn)g_set_enabled->methodPointer)(self, true, g_set_enabled);
    }
}

static void enter_2d_mode(void)
{
    if (!g_xr_instance || !g_xr_manager || !g_xr_loader || !g_disable_vr) {
        LOG("2D mode: XR methods missing (%p %p %p %p)", (void *)g_xr_instance, (void *)g_xr_manager,
            (void *)g_xr_loader, (void *)g_disable_vr);
        return;
    }
    void *settings = ((GetStatic_fn)g_xr_instance->methodPointer)(g_xr_instance);
    void *manager = settings ? ((GetObj_fn)g_xr_manager->methodPointer)(settings, g_xr_manager) : NULL;
    void *loader = manager ? ((GetObj_fn)g_xr_loader->methodPointer)(manager, g_xr_loader) : NULL;
    Il2CppClass *klass = loader ? *(Il2CppClass **)loader : NULL;
    const char *name = klass && il2cpp.class_get_name ? il2cpp.class_get_name(klass) : "?";
    LOG("2D mode: XRGeneralSettings=%p manager=%p activeLoader=%p (%s)", settings, manager, loader, name);
    if (!loader || strcmp(name, "PSVRLoader") != 0)
        return;
    bool ok = ((GetBool_fn)g_disable_vr->methodPointer)(loader, g_disable_vr);
    LOG("2D mode: DisableVRAndEnable2DReprojection -> %d", ok);
}

static const MethodInfo *core(const char *klass, const char *method)
{
    return bridge_find_method("UnityEngine.CoreModule", "UnityEngine", klass, method, 0);
}

typedef void (*SetInt_fn)(void *, int, const MethodInfo *);
typedef void (*SetFloat_fn)(void *, float, const MethodInfo *);

// FPFC's OnEnable sets the camera to mono at _cameraFov, but while XR was still on Unity kept the
// stereo settings (stereoTargetEye stayed Both, FOV stayed the headset's). Apply them again in 2D.
static void reapply_camera(void *fpfc)
{
    uint8_t *p = fpfc;
    void *cam = *(void **)(p + 0x30); // FirstPersonFlyingController._camera
    float fov = *(float *)(p + 0x38); // _cameraFov
    const MethodInfo *se = bridge_find_method("UnityEngine.CoreModule", "UnityEngine", "Camera", "set_stereoTargetEye", 1);
    const MethodInfo *fv = bridge_find_method("UnityEngine.CoreModule", "UnityEngine", "Camera", "set_fieldOfView", 1);
    const MethodInfo *ra = core("Camera", "ResetAspect");
    if (!cam || !se || !fv || !ra) {
        LOG("camera: can't re-apply (cam=%p %p %p %p)", cam, (void *)se, (void *)fv, (void *)ra);
        return;
    }
    ((SetInt_fn)se->methodPointer)(cam, 0 /* StereoTargetEyeMask.None */, se);
    ((SetFloat_fn)fv->methodPointer)(cam, fov, fv);
    ((OnEnable_fn)ra->methodPointer)(cam, ra);
    LOG("camera: re-applied mono, fov %.1f", fov);
}

static void hook_OnEnable(void *self, const MethodInfo *mi)
{
    LOG("FirstPersonFlyingController.OnEnable(%p): FPFC is turning on", self);
    orig_OnEnable(self, mi);
    LOG("FirstPersonFlyingController.OnEnable done");
    // move_speed scales the game's own value; remember it so a second OnEnable doesn't compound.
    static float base_move;
    float *move = (float *)((uint8_t *)self + FPFC_MOVE_SENSITIVITY);
    if (base_move == 0.0f)
        base_move = *move;
    *move = base_move * g_config.move_speed;
    if (g_config.move_speed != 1.0f)
        LOG("move speed %.2f -> %.2f", base_move, *move);
    enter_2d_mode();
    reapply_camera(self);
}

static uintptr_t method_ptr(const MethodInfo *m) { return m ? (uintptr_t)m->methodPointer : 0; }

// The "Connect PlayStation VR" dialog. PSVRDeviceManager.ShowSetupDialog subscribes to
// HmdSetupDialog.onHmdSetupDialogCompleted and calls the engine icall OpenAsyncNative directly
// (inlined; the managed OpenAsync/Open wrappers are never called). Unity later reports the result
// through the managed HmdSetupDialog.FireHmdSetupDialogCompleted. So: replace the icall with one
// that opens nothing, and on the next PSVRDeviceManager.Tick fire (Finished, UserCanceled), as if
// the player had pressed Cancel. With "fpfc" set the game then carries on without a headset.
#define HMD_DIALOG_ICALL "UnityEngine.PS4.VR.HmdSetupDialog::OpenAsyncNative(System.Int32,System.Boolean)"
#define DIALOG_STATUS_FINISHED 3
#define DIALOG_RESULT_USER_CANCELED 1
typedef void (*FireDialog_fn)(int status, int result, const MethodInfo *);
static const MethodInfo *g_fire_dialog; // HmdSetupDialog.FireHmdSetupDialogCompleted (private static)
static volatile int g_dialog_cancel_pending;
static OnEnable_fn orig_Tick;

static int fake_OpenAsyncNative(int user_id, bool disable_handover_screen)
{
    LOG("HmdSetupDialog.OpenAsyncNative(user 0x%x): not opening the system dialog, will report UserCanceled", user_id);
    g_dialog_cancel_pending = 1;
    return 0; // SCE_OK
}

static void hook_Tick(void *self, const MethodInfo *mi)
{
    g_psvr_device_manager = self;
    orig_Tick(self, mi);
    if (g_active) {
        input_tick();
        UiFrame frame;
        input_look_frame(&frame);
        ui_place_level_camera(&frame);
        cmd_frame(&frame); // command socket: main thread, every frame in every scene
    }
    if (g_dialog_cancel_pending && g_fire_dialog) {
        g_dialog_cancel_pending = 0;
        LOG("firing HmdSetupDialog completed (Finished, UserCanceled)");
        ((FireDialog_fn)g_fire_dialog->methodPointer)(DIALOG_STATUS_FINISHED, DIALOG_RESULT_USER_CANCELED, g_fire_dialog);
    }
}

// auto mode. The game shows the real dialog when no headset is connected. On UserCanceled,
// SetupHmdDeviceAsync opens it again unless PSVRDeviceManager._debugSkipHmdRequirement is set, and
// otherwise carries on without a headset. So when the result arrives (before the game's handler
// sees it), set that flag and turn FPFC on. A connected headset never shows the dialog: VR as usual.
static FireDialog_fn orig_FireDialog;

static void activate(const char *why)
{
    if (g_active)
        return;
    g_active = 1;
    if (g_psvr_device_manager)
        *((uint8_t *)g_psvr_device_manager + PSVRDM_DEBUG_SKIP_HMD_REQUIREMENT) = 1;
    LOG("FPFC on: %s (PSVRDeviceManager %p)", why, g_psvr_device_manager);
}

static void hook_FireDialog(int status, int result, const MethodInfo *mi)
{
    LOG("HmdSetupDialog completed: status %d, result %d", status, result);
    if (result == DIALOG_RESULT_USER_CANCELED && g_config.enabled == FPFC_MODE_AUTO)
        activate("headset dialog cancelled");
    orig_FireDialog(status, result, mi);
}

static bool hook_EnableVR(void *self, const MethodInfo *mi)
{
    bool r = orig_EnableVR(self, mi);
    LOG("PSVRLoader.EnableVRAndDisable2DReprojection(%p) called by the game -> %d", self, r);
    return r;
}


int fpfc_install_hooks(void)
{
    int failed = 0;

    if (g_config.enabled == FPFC_MODE_OFF) {
        LOG("enabled = off: FPFC hooks not installed");
        return 0;
    }
    if (g_config.enabled == FPFC_MODE_ON)
        activate("enabled = on");

    g_string_class = bridge_find_class("mscorlib", "System", "String");

    // The source of every parsed command line (CustomizableEnvironmentCommandLineArgsProvider and
    // ParseEnvironmentCommandLine both call it).
    const MethodInfo *get_args = bridge_find_method("BGLib.DotnetExtension", "BGLib.DotnetExtension.CommandLine",
                                                    "CommandLineParser", "GetCommandLineArgs", 0);
    if (!hook_install("GetCommandLineArgs", method_ptr(get_args), (void *)hook_GetCommandLineArgs,
                      (void **)&orig_GetCommandLineArgs))
        failed++;

    g_get_enabled = bridge_find_method("Main", "", "FirstPersonFlyingControllerEnableHandler",
                                       "get_flyingControllerEnabled", 0);
    g_set_enabled = bridge_find_method("Main", "", "FirstPersonFlyingControllerEnableHandler",
                                       "set_flyingControllerEnabled", 1);
    const MethodInfo *install = bridge_find_method("Main", "", "FirstPersonFlyingControllerEnableHandler",
                                                   "InstallDependencies", 1);
    if (!hook_install("InstallDependencies", method_ptr(install), (void *)hook_InstallDependencies,
                      (void **)&orig_InstallDependencies))
        failed++;

    const MethodInfo *on_enable = bridge_find_method("Main", "", "FirstPersonFlyingController", "OnEnable", 0);
    if (!hook_install("FPFC.OnEnable", method_ptr(on_enable), (void *)hook_OnEnable, (void **)&orig_OnEnable))
        failed++;

    g_xr_instance = bridge_find_method("Unity.XR.Management", "UnityEngine.XR.Management", "XRGeneralSettings",
                                       "get_Instance", 0);
    g_xr_manager = bridge_find_method("Unity.XR.Management", "UnityEngine.XR.Management", "XRGeneralSettings",
                                      "get_Manager", 0);
    g_xr_loader = bridge_find_method("Unity.XR.Management", "UnityEngine.XR.Management", "XRManagerSettings",
                                     "get_activeLoader", 0);
    g_disable_vr = bridge_find_method("Unity.XR.PSVR", "UnityEngine.PS4.XR", "PSVRLoader",
                                      "DisableVRAndEnable2DReprojection", 0);
    const MethodInfo *enable_vr = bridge_find_method("Unity.XR.PSVR", "UnityEngine.PS4.XR", "PSVRLoader",
                                                     "EnableVRAndDisable2DReprojection", 0);
    if (!hook_install("PSVRLoader.EnableVR", method_ptr(enable_vr), (void *)hook_EnableVR, (void **)&orig_EnableVR))
        failed++;

    g_fire_dialog = bridge_find_method("UnityEngine.PS4VRModule", "UnityEngine.PS4.VR", "HmdSetupDialog",
                                       "FireHmdSetupDialogCompleted", 2);
    const MethodInfo *tick = bridge_find_method("HMLib", "", "PSVRDeviceManager", "Tick", 0);
    if (!g_fire_dialog || !hook_install("PSVRDeviceManager.Tick", method_ptr(tick), (void *)hook_Tick, (void **)&orig_Tick)) {
        failed++;
    } else if (!hook_install("HmdSetupDialog.FireCompleted", method_ptr(g_fire_dialog), (void *)hook_FireDialog,
                             (void **)&orig_FireDialog)) {
        failed++;
    } else if (g_config.enabled == FPFC_MODE_AUTO) {
        LOG("enabled = auto: the headset dialog stays; cancelling it turns FPFC on");
    } else if (!il2cpp.add_internal_call || !il2cpp.resolve_icall) {
        LOG("il2cpp_add_internal_call missing, the PSVR setup dialog will still open");
        failed++;
    } else {
        void *before = il2cpp.resolve_icall(HMD_DIALOG_ICALL);
        il2cpp.add_internal_call(HMD_DIALOG_ICALL, (void *)fake_OpenAsyncNative);
        void *after = il2cpp.resolve_icall(HMD_DIALOG_ICALL);
        LOG("icall %s: %p -> %p", HMD_DIALOG_ICALL, before, after);
        if (after != (void *)fake_OpenAsyncNative)
            failed++;
    }

    LOG("FPFC hooks installed, %d failed", failed);
    return failed;
}
