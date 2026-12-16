#include "cmd.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <orbis/Net.h>
#include <orbis/libkernel.h>

#include "log.h"

#define REPLY_CAP (256 * 1024)
#define LINE_CAP 512
#define WAIT_TIMEOUT_US (10 * 1000000ull)

typedef struct {
    uint8_t len;
    uint8_t family;
    uint16_t port; // network byte order
    uint32_t addr;
    uint8_t zero[8];
} SockaddrIn;

// Mailbox between the socket thread and the main thread. One command at a time.
enum { IDLE, POSTED, RUNNING, DONE };
static volatile int g_state = IDLE;
static volatile int g_abandoned; // socket thread gave up waiting; main thread resets when done
static char g_line[LINE_CAP];
static char g_reply_buf[REPLY_CAP];
static UiOut g_reply = {g_reply_buf, REPLY_CAP, 0};
static bool g_continuing;

static int load(volatile int *p) { return __atomic_load_n(p, __ATOMIC_ACQUIRE); }
static void store(volatile int *p, int v) { __atomic_store_n(p, v, __ATOMIC_RELEASE); }

static void finish(void)
{
    if (load(&g_abandoned)) {
        store(&g_abandoned, 0);
        store(&g_state, IDLE);
    } else {
        store(&g_state, DONE);
    }
}

void cmd_frame(const UiFrame *f)
{
    int s = load(&g_state);
    if (s == POSTED) {
        store(&g_state, RUNNING);
        g_continuing = ui_start(g_line, f, &g_reply);
        if (!g_continuing)
            finish();
    } else if (s == RUNNING && g_continuing) {
        g_continuing = ui_step(f, &g_reply);
        if (!g_continuing)
            finish();
    }
}

static void send_all(int fd, const char *p, size_t n)
{
    while (n > 0) {
        int r = sceNetSend(fd, p, n, 0);
        if (r <= 0)
            return;
        p += r;
        n -= (size_t)r;
    }
}

static void send_str(int fd, const char *s) { send_all(fd, s, strlen(s)); }

static void run_line(int fd, const char *line)
{
    if (load(&g_state) != IDLE) {
        send_str(fd, "{\"ok\":false,\"error\":\"busy with an earlier command\"}\n");
        return;
    }
    snprintf(g_line, sizeof(g_line), "%s", line);
    store(&g_state, POSTED);
    uint64_t start = sceKernelGetProcessTime();
    while (load(&g_state) != DONE) {
        if (sceKernelGetProcessTime() - start > WAIT_TIMEOUT_US) {
            // Never picked up: FPFC isn't on, or the camera isn't running (loading).
            int expected = POSTED;
            if (__atomic_compare_exchange_n(&g_state, &expected, IDLE, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
                send_str(fd, "{\"ok\":false,\"error\":\"timed out: FPFC is not running (off, or loading)\"}\n");
            else {
                store(&g_abandoned, 1);
                send_str(fd, "{\"ok\":false,\"error\":\"timed out while running\"}\n");
            }
            return;
        }
        sceKernelUsleep(2000);
    }
    send_all(fd, g_reply.buf, g_reply.len);
    send_str(fd, "\n");
    store(&g_state, IDLE);
}

static void serve(int fd)
{
    char buf[LINE_CAP];
    size_t len = 0;
    for (;;) {
        int r = sceNetRecv(fd, buf + len, sizeof(buf) - 1 - len, 0);
        if (r <= 0)
            return;
        len += (size_t)r;
        buf[len] = 0;
        char *nl;
        while ((nl = memchr(buf, '\n', len)) != NULL) {
            *nl = 0;
            if (nl > buf && nl[-1] == '\r')
                nl[-1] = 0;
            if (buf[0])
                run_line(fd, buf);
            size_t used = (size_t)(nl + 1 - buf);
            memmove(buf, nl + 1, len - used);
            len -= used;
        }
        if (len == sizeof(buf) - 1) {
            send_str(fd, "{\"ok\":false,\"error\":\"line too long\"}\n");
            len = 0;
        }
    }
}

static void *__attribute__((force_align_arg_pointer)) cmd_thread(void *arg)
{
    (void)arg;
    int s = sceNetSocket("fpfc_cmd", ORBIS_NET_AF_INET, ORBIS_NET_SOCK_STREAM, 0);
    if (s < 0) {
        LOG("cmd: socket failed 0x%x", s);
        return NULL;
    }
    int one = 1;
    sceNetSetsockopt(s, 0xffff /* SOL_SOCKET */, 0x0004 /* SO_REUSEADDR */, &one, sizeof(one));
    SockaddrIn addr;
    memset(&addr, 0, sizeof(addr));
    addr.len = sizeof(addr);
    addr.family = ORBIS_NET_AF_INET;
    addr.port = sceNetHtons(CMD_PORT);
    int r = sceNetBind(s, (OrbisNetSockaddr *)&addr, sizeof(addr));
    if (r < 0 || (r = sceNetListen(s, 2)) < 0) {
        LOG("cmd: bind/listen on port %d failed 0x%x", CMD_PORT, r);
        sceNetSocketClose(s);
        return NULL;
    }
    LOG("cmd: listening on port %d", CMD_PORT);
    for (;;) {
        int c = sceNetAccept(s, NULL, NULL);
        if (c < 0) {
            LOG("cmd: accept failed 0x%x", c);
            sceKernelUsleep(1000000);
            continue;
        }
        serve(c);
        sceNetSocketClose(c);
    }
    return NULL;
}

void cmd_start(void)
{
    OrbisPthread t;
    int rc = scePthreadCreate(&t, NULL, cmd_thread, NULL, "fpfc_cmd");
    if (rc != 0)
        LOG("cmd: thread create failed 0x%x", rc);
}
