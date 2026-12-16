// FPFCMode: first-person flying camera for Beat Saber on PS4 (GoldHEN plugin).
// Waits for the IL2CPP runtime, then installs the FPFC hooks (src/fpfc.c).

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <GoldHEN.h>
#include <orbis/libkernel.h>

#include "bridge/il2cpp_bridge.h"
#include "cmd.h"
#include "config.h"
#include "fpfc.h"
#include "input.h"
#include "log.h"

#define attr_public __attribute__((visibility("default")))
// GoldHEN calls the plugin entry points with a misaligned stack; realign so -O2 SSE stores do not fault.
#define attr_entry __attribute__((force_align_arg_pointer))
#define attr_module_hidden __attribute__((weak)) __attribute__((visibility("hidden")))

attr_public const char *g_pluginName = "fpfc";
attr_public const char *g_pluginDesc = "First-person flying camera for Beat Saber (CUSA12878)";
attr_public const char *g_pluginAuth = "Siggi";
attr_public uint32_t g_pluginVersion = FPFC_VERSION;

#define GAME_TITLE_ID "CUSA12878"
// From the offline dump of patch 2.04 (docs/ps4-il2cpp-findings.md), used only as a cross-check.
#define DUMP_RVA_INSTALL_DEPENDENCIES 0x01BA5C50u

static volatile int g_hooks_failed = -1;

// Runs on the game's main thread right after il2cpp_init returns, before any managed code.
static void on_runtime_ready(void)
{
    int failed = fpfc_install_hooks();
    if (g_config.enabled != FPFC_MODE_OFF)
        failed += input_install_hooks();
    g_hooks_failed = failed;
}

static void *attr_entry main_thread(void *arg)
{
    if (!bridge_start(120 * 1000, on_runtime_ready))
        goto out;
    if (!bridge_wait_ready(120 * 1000))
        goto out;
    int failed = g_hooks_failed;
    if (g_config.enabled != FPFC_MODE_OFF)
        cmd_start();

    uintptr_t addr = bridge_method_addr("Main", "", "FirstPersonFlyingControllerEnableHandler",
                                        "InstallDependencies", 1);
    uintptr_t rva = bridge_rva(addr);
    LOG("FirstPersonFlyingControllerEnableHandler.InstallDependencies at %p (rva 0x%lx, dump 0x%x) -> %s",
        (void *)addr, (unsigned long)rva, DUMP_RVA_INSTALL_DEPENDENCIES,
        rva == DUMP_RVA_INSTALL_DEPENDENCIES ? "MATCH" : "MISMATCH");
    notify("FPFC: %s", failed ? "some hooks failed (see fpfc.log)" : "hooks installed");

out:
    LOG("main thread done");
    scePthreadExit(NULL);
    return NULL;
}

int32_t attr_public attr_entry plugin_load(int32_t argc, const char *argv[])
{
    struct proc_info info;
    memset(&info, 0, sizeof(info));
    int have_info = sys_sdk_proc_info(&info) == 0;
    // Only touch the log file inside the game, so other titles never truncate it.
    if (!have_info || strcmp(info.titleid, GAME_TITLE_ID) == 0)
        log_open();
    if (have_info) {
        LOG("loaded v%x (%s) into %s %s pid=%d", FPFC_VERSION, FPFC_GIT_REV, info.titleid, info.version, info.pid);
        if (strcmp(info.titleid, GAME_TITLE_ID) != 0) {
            LOG("not %s, staying idle", GAME_TITLE_ID);
            return 0;
        }
    } else {
        LOG("loaded v%x (%s), sys_sdk_proc_info failed", FPFC_VERSION, FPFC_GIT_REV);
    }

    config_load();
    notify("FPFC plugin loaded (%s), enabled = %s", FPFC_GIT_REV, config_mode_name(g_config.enabled));

    OrbisPthread thread;
    int rc = scePthreadCreate(&thread, NULL, main_thread, NULL, "fpfc_main");
    if (rc != 0)
        LOG("scePthreadCreate failed: 0x%x", rc);
    return 0;
}

int32_t attr_public attr_entry plugin_unload(int32_t argc, const char *argv[])
{
    LOG("unloaded");
    return 0;
}

int32_t attr_module_hidden module_start(int64_t argc, const void *args) { return 0; }
int32_t attr_module_hidden module_stop(int64_t argc, const void *args) { return 0; }
