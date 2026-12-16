// FPFCMode: first-person flying camera for Beat Saber on PS4 (GoldHEN plugin).
// Step 4 (hello world): find the IL2CPP module, resolve the il2cpp API, look up one
// method by name and compare it with the offline dump.

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <GoldHEN.h>
#include <orbis/libkernel.h>

#include "bridge/il2cpp_bridge.h"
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

static void *attr_entry main_thread(void *arg)
{
    if (!bridge_wait_for_module(120 * 1000))
        goto out;
    if (bridge_resolve_api() != 0)
        goto out;
    if (!bridge_wait_for_runtime(120 * 1000))
        goto out;

    uintptr_t addr = bridge_method_addr("Main", "", "FirstPersonFlyingControllerEnableHandler",
                                        "InstallDependencies", 1);
    uintptr_t rva = bridge_rva(addr);
    LOG("FirstPersonFlyingControllerEnableHandler.InstallDependencies at %p (rva 0x%lx, dump 0x%x) -> %s",
        (void *)addr, (unsigned long)rva, DUMP_RVA_INSTALL_DEPENDENCIES,
        rva == DUMP_RVA_INSTALL_DEPENDENCIES ? "MATCH" : "MISMATCH");
    notify("FPFC: IL2CPP bridge %s", rva == DUMP_RVA_INSTALL_DEPENDENCIES ? "OK" : "rva mismatch");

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

    notify("FPFC plugin loaded (%s)", FPFC_GIT_REV);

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
