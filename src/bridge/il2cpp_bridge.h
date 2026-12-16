#pragma once
// Minimal IL2CPP bridge: find the game's IL2CPP module, resolve the il2cpp_* API
// by name, and look up classes/methods by name. Intended to be shared with
// CustomMaps later (see PLAN.md), so keep it free of FPFC-specific code.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct Il2CppDomain Il2CppDomain;
typedef struct Il2CppAssembly Il2CppAssembly;
typedef struct Il2CppImage Il2CppImage;
typedef struct Il2CppClass Il2CppClass;
typedef struct Il2CppThread Il2CppThread;
typedef struct Il2CppObject Il2CppObject;
typedef struct Il2CppString Il2CppString;
typedef struct Il2CppArray Il2CppArray;

// MethodInfo layout (metadata v29-v31): the native code pointer is the first field.
typedef struct MethodInfo {
    void *methodPointer;
} MethodInfo;

typedef struct Il2CppApi {
    Il2CppDomain *(*domain_get)(void);
    const Il2CppAssembly **(*domain_get_assemblies)(const Il2CppDomain *, size_t *);
    const Il2CppImage *(*assembly_get_image)(const Il2CppAssembly *);
    const char *(*image_get_name)(const Il2CppImage *);
    const Il2CppImage *(*get_corlib)(void);
    Il2CppClass *(*class_from_name)(const Il2CppImage *, const char *, const char *);
    const MethodInfo *(*class_get_method_from_name)(Il2CppClass *, const char *, int);
    Il2CppThread *(*thread_attach)(Il2CppDomain *);
    Il2CppString *(*string_new)(const char *);
    Il2CppArray *(*array_new)(Il2CppClass *, uintptr_t);
} Il2CppApi;

typedef struct Il2CppModule {
    int32_t handle;
    uintptr_t base;      // load address of segment 0 (code); dump addresses are relative to this
    uint32_t code_size;
    char name[256];
} Il2CppModule;

extern Il2CppApi il2cpp;
extern Il2CppModule il2cpp_module;

// Blocks until the IL2CPP module is loaded (or timeout). Returns false on timeout.
bool bridge_wait_for_module(uint32_t timeout_ms);
// Resolves the il2cpp_* exports. Returns the number that failed (0 = all good).
int bridge_resolve_api(void);
// Blocks until il2cpp_init has run (corlib loaded), then attaches the calling thread.
bool bridge_wait_for_runtime(uint32_t timeout_ms);

// Lookups. `assembly` may be NULL to search every image (e.g. "Main.dll").
Il2CppClass *bridge_find_class(const char *assembly, const char *ns, const char *name);
const MethodInfo *bridge_find_method(const char *assembly, const char *ns, const char *klass,
                                     const char *method, int argc);
// Convenience: native address of a method, or 0.
uintptr_t bridge_method_addr(const char *assembly, const char *ns, const char *klass,
                             const char *method, int argc);
static inline uintptr_t bridge_rva(uintptr_t addr) { return addr ? addr - il2cpp_module.base : 0; }
