#include "bridge/hook.h"

#include <string.h>

#include <HDE64.h>
#include <orbis/libkernel.h>

#include "log.h"

#define PROT_RWX 0x07
#define MAP_PRIVATE_ 0x0002
#define MAP_ANON_ 0x1000

// jmp qword ptr [rip+0]; .quad dest
#define ABS_JMP_SIZE 14
#define MAX_PROLOGUE 32
#define POOL_SIZE 0x10000
#define SLOT_SIZE 64

static uint8_t *g_pool;     // trampoline pool near the IL2CPP module
static uint32_t g_pool_used;

static void write_abs_jmp(uint8_t *at, uintptr_t dest)
{
    static const uint8_t jmp[6] = {0xFF, 0x25, 0x00, 0x00, 0x00, 0x00};
    memcpy(at, jmp, sizeof(jmp));
    memcpy(at + 6, &dest, sizeof(dest));
}

static bool within_rel32(uintptr_t a, uintptr_t b)
{
    int64_t d = (int64_t)(a - b);
    return d > -0x7fff0000LL && d < 0x7fff0000LL;
}

// Find executable memory within +-2 GB of `near` by trying address hints below it.
static uint8_t *alloc_pool_near(uintptr_t near)
{
    for (uintptr_t step = 1; step <= 32; step++) {
        uintptr_t hint = (near - step * 0x2000000ULL) & ~0xFFFFULL; // 32 MB steps down
        void *p = NULL;
        if (sceKernelMmap((void *)hint, POOL_SIZE, PROT_RWX, MAP_PRIVATE_ | MAP_ANON_, -1, 0, &p) == 0 && p) {
            if (within_rel32((uintptr_t)p, near) && within_rel32((uintptr_t)p + POOL_SIZE, near))
                return p;
            sceKernelMunmap(p, POOL_SIZE);
        }
    }
    return NULL;
}

static uint8_t *alloc_slot(uintptr_t target)
{
    if (!g_pool) {
        g_pool = alloc_pool_near(target);
        if (!g_pool)
            return NULL;
        LOG("hook: trampoline pool at %p", (void *)g_pool);
    }
    if (!within_rel32((uintptr_t)g_pool, target) || g_pool_used + SLOT_SIZE > POOL_SIZE)
        return NULL;
    uint8_t *slot = g_pool + g_pool_used;
    g_pool_used += SLOT_SIZE;
    return slot;
}

static int imm_size(uint32_t flags)
{
    if (flags & F_IMM64) return 8;
    if (flags & F_IMM32) return 4;
    if (flags & F_IMM16) return 2;
    if (flags & F_IMM8) return 1;
    return 0;
}

// Copy whole instructions from `src` covering at least ABS_JMP_SIZE bytes into `dst`
// (which will execute at address `dst`), fixing RIP-relative displacements and rel32
// branches. Returns the number of source bytes copied, or 0 if it can't be relocated.
static size_t relocate_prologue(const char *name, uintptr_t src, uint8_t *dst)
{
    size_t off = 0;
    while (off < ABS_JMP_SIZE) {
        hde64s hs;
        unsigned len = hde64_disasm((const void *)(src + off), &hs);
        if ((hs.flags & F_ERROR) || len == 0 || off + len > MAX_PROLOGUE) {
            LOG("hook %s: can't decode instruction at +%zu", name, off);
            return 0;
        }
        memcpy(dst + off, (const void *)(src + off), len);
        int64_t delta = (int64_t)((src + off) - ((uintptr_t)dst + off));

        if ((hs.flags & F_MODRM) && hs.modrm_mod == 0 && hs.modrm_rm == 5) {
            // RIP-relative memory operand: disp32 sits just before any immediate.
            size_t disp_at = len - imm_size(hs.flags) - 4;
            int32_t disp;
            memcpy(&disp, dst + off + disp_at, 4);
            int64_t nd = (int64_t)disp + delta;
            if (nd != (int32_t)nd) {
                LOG("hook %s: rip-relative operand out of range", name);
                return 0;
            }
            int32_t nd32 = (int32_t)nd;
            memcpy(dst + off + disp_at, &nd32, 4);
        } else if (hs.flags & F_RELATIVE) {
            if (!(hs.flags & F_IMM32)) {
                LOG("hook %s: short relative branch in prologue at +%zu (unsupported)", name, off);
                return 0;
            }
            int32_t rel;
            memcpy(&rel, dst + off + len - 4, 4);
            int64_t nr = (int64_t)rel + delta;
            if (nr != (int32_t)nr) {
                LOG("hook %s: branch out of range", name);
                return 0;
            }
            int32_t nr32 = (int32_t)nr;
            memcpy(dst + off + len - 4, &nr32, 4);
        }
        off += len;
    }
    return off;
}

bool hook_install(const char *name, uintptr_t target, void *replacement, void **original)
{
    if (!target || !replacement) {
        LOG("hook %s: null target/replacement", name);
        return false;
    }
    uint8_t *tramp = alloc_slot(target);
    if (!tramp) {
        LOG("hook %s: no trampoline memory near %p", name, (void *)target);
        return false;
    }
    size_t copied = relocate_prologue(name, target, tramp);
    if (!copied)
        return false;
    write_abs_jmp(tramp + copied, target + copied);

    if (sceKernelMprotect((void *)(target & ~0x3FFFULL), 0x8000, PROT_RWX) != 0) {
        LOG("hook %s: mprotect failed", name);
        return false;
    }
    if (original)
        *original = tramp;
    // Pad the rest of the overwritten instructions with int3 so a stray jump traps loudly.
    uint8_t patch[MAX_PROLOGUE];
    write_abs_jmp(patch, (uintptr_t)replacement);
    memset(patch + ABS_JMP_SIZE, 0xCC, copied - ABS_JMP_SIZE);
    memcpy((void *)target, patch, copied);

    LOG("hook %s: %p -> %p (prologue %zu bytes, trampoline %p)", name, (void *)target, replacement, copied,
        (void *)tramp);
    return true;
}
