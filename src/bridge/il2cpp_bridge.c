#include "bridge/il2cpp_bridge.h"

#include <orbis/libkernel.h>
#include <strings.h>
#include <string.h>

#include "log.h"

Il2CppApi il2cpp;
Il2CppModule il2cpp_module;

// The file is Il2CppUserAssemblies.prx in the base game and Il2cppUserAssemblies.prx in the patch.
static bool is_il2cpp_module_name(const char *name)
{
    return strcasecmp(name, "Il2CppUserAssemblies.prx") == 0 ||
           strcasecmp(name, "Il2CppUserAssemblies") == 0;
}

static bool find_module(void)
{
    OrbisKernelModule handles[256];
    size_t count = 0;
    // size = capacity in entries; available = number of loaded modules.
    if (sceKernelGetModuleList(handles, 256, &count) != 0)
        return false;
    if (count > 256)
        count = 256;

    for (size_t i = 0; i < count; i++) {
        OrbisKernelModuleInfo info;
        memset(&info, 0, sizeof(info));
        info.size = sizeof(info);
        if (sceKernelGetModuleInfo(handles[i], &info) != 0)
            continue;
        if (!is_il2cpp_module_name(info.name))
            continue;
        il2cpp_module.handle = handles[i];
        il2cpp_module.base = (uintptr_t)info.segmentInfo[0].address;
        il2cpp_module.code_size = info.segmentInfo[0].size;
        strncpy(il2cpp_module.name, info.name, sizeof(il2cpp_module.name) - 1);
        return true;
    }
    return false;
}

bool bridge_wait_for_module(uint32_t timeout_ms)
{
    for (uint32_t waited = 0; waited <= timeout_ms; waited += 50) {
        if (find_module()) {
            LOG("module %s handle=%d base=0x%lx code_size=0x%x (after ~%u ms)", il2cpp_module.name,
                il2cpp_module.handle, (unsigned long)il2cpp_module.base, il2cpp_module.code_size, waited);
            return true;
        }
        sceKernelUsleep(50 * 1000);
    }
    LOG("timed out after %u ms waiting for the IL2CPP module", timeout_ms);
    return false;
}

#define RESOLVE(field, sym)                                                            \
    do {                                                                               \
        void *p_ = NULL;                                                               \
        if (sceKernelDlsym(il2cpp_module.handle, sym, &p_) != 0 || !p_) {              \
            LOG("dlsym %s failed", sym);                                               \
            failed++;                                                                  \
        }                                                                              \
        *(void **)&il2cpp.field = p_;                                                  \
    } while (0)

int bridge_resolve_api(void)
{
    int failed = 0;
    RESOLVE(domain_get, "il2cpp_domain_get");
    RESOLVE(domain_get_assemblies, "il2cpp_domain_get_assemblies");
    RESOLVE(assembly_get_image, "il2cpp_assembly_get_image");
    RESOLVE(image_get_name, "il2cpp_image_get_name");
    RESOLVE(get_corlib, "il2cpp_get_corlib");
    RESOLVE(class_from_name, "il2cpp_class_from_name");
    RESOLVE(class_get_method_from_name, "il2cpp_class_get_method_from_name");
    RESOLVE(thread_attach, "il2cpp_thread_attach");
    RESOLVE(string_new, "il2cpp_string_new");
    RESOLVE(array_new, "il2cpp_array_new");
    LOG("il2cpp API resolved, %d failed (il2cpp_domain_get=%p)", failed, (void *)il2cpp.domain_get);
    return failed;
}

bool bridge_wait_for_runtime(uint32_t timeout_ms)
{
    if (!il2cpp.get_corlib || !il2cpp.domain_get || !il2cpp.thread_attach)
        return false;
    // il2cpp_get_corlib just returns a static that il2cpp_init sets, so polling it is side-effect free.
    // (il2cpp_domain_get would lazily create the domain, so don't poll that.)
    for (uint32_t waited = 0; waited <= timeout_ms; waited += 50) {
        if (il2cpp.get_corlib()) {
            Il2CppDomain *domain = il2cpp.domain_get();
            il2cpp.thread_attach(domain);
            LOG("IL2CPP runtime ready after ~%u ms, domain=%p, thread attached", waited, (void *)domain);
            return true;
        }
        sceKernelUsleep(50 * 1000);
    }
    LOG("timed out after %u ms waiting for il2cpp_init", timeout_ms);
    return false;
}

static bool image_matches(const char *image_name, const char *assembly)
{
    if (!assembly)
        return true;
    if (strcmp(image_name, assembly) == 0)
        return true;
    // Allow "Main" for "Main.dll".
    size_t n = strlen(assembly);
    return strncmp(image_name, assembly, n) == 0 && strcmp(image_name + n, ".dll") == 0;
}

Il2CppClass *bridge_find_class(const char *assembly, const char *ns, const char *name)
{
    size_t count = 0;
    const Il2CppAssembly **assemblies = il2cpp.domain_get_assemblies(il2cpp.domain_get(), &count);
    for (size_t i = 0; i < count; i++) {
        const Il2CppImage *image = il2cpp.assembly_get_image(assemblies[i]);
        if (!image || !image_matches(il2cpp.image_get_name(image), assembly))
            continue;
        Il2CppClass *klass = il2cpp.class_from_name(image, ns ? ns : "", name);
        if (klass)
            return klass;
    }
    LOG("class not found: [%s] %s.%s", assembly ? assembly : "*", ns ? ns : "", name);
    return NULL;
}

const MethodInfo *bridge_find_method(const char *assembly, const char *ns, const char *klass,
                                     const char *method, int argc)
{
    Il2CppClass *c = bridge_find_class(assembly, ns, klass);
    if (!c)
        return NULL;
    const MethodInfo *m = il2cpp.class_get_method_from_name(c, method, argc);
    if (!m)
        LOG("method not found: %s.%s::%s/%d", ns ? ns : "", klass, method, argc);
    return m;
}

uintptr_t bridge_method_addr(const char *assembly, const char *ns, const char *klass,
                             const char *method, int argc)
{
    const MethodInfo *m = bridge_find_method(assembly, ns, klass, method, argc);
    return m ? (uintptr_t)m->methodPointer : 0;
}
