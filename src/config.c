#include "config.h"

#include <ctype.h>
#include <string.h>

#include <orbis/libkernel.h>

#include "log.h"

FpfcConfig g_config = {
    .enabled = FPFC_MODE_AUTO,
    .look_speed = 120.0f,
    .move_speed = 1.0f,
    .invert_y = false,
};

const char *config_mode_name(FpfcMode mode)
{
    switch (mode) {
    case FPFC_MODE_OFF: return "off";
    case FPFC_MODE_ON: return "on";
    default: return "auto";
    }
}

static char *trim(char *s)
{
    while (*s && isspace((unsigned char)*s))
        s++;
    char *e = s + strlen(s);
    while (e > s && isspace((unsigned char)e[-1]))
        *--e = 0;
    return s;
}

static bool lower_equals(const char *s, const char *lower)
{
    for (; *s && *lower; s++, lower++)
        if (tolower((unsigned char)*s) != *lower)
            return false;
    return *s == 0 && *lower == 0;
}

static int parse_bool(const char *v) // 1, 0, or -1 if not a boolean
{
    if (lower_equals(v, "on") || lower_equals(v, "true") || lower_equals(v, "yes") || lower_equals(v, "1"))
        return 1;
    if (lower_equals(v, "off") || lower_equals(v, "false") || lower_equals(v, "no") || lower_equals(v, "0"))
        return 0;
    return -1;
}

// Plain decimal ("120", "1.5", "-0.25"). Returns false on anything else.
static bool parse_float(const char *s, float *out)
{
    float sign = 1.0f, v = 0.0f, scale = 0.1f;
    bool digits = false, frac = false;
    if (*s == '-' || *s == '+')
        sign = *s++ == '-' ? -1.0f : 1.0f;
    for (; *s; s++) {
        if (*s == '.' && !frac) {
            frac = true;
        } else if (isdigit((unsigned char)*s)) {
            digits = true;
            if (frac) {
                v += (float)(*s - '0') * scale;
                scale *= 0.1f;
            } else {
                v = v * 10.0f + (float)(*s - '0');
            }
        } else {
            return false;
        }
    }
    if (!digits)
        return false;
    *out = sign * v;
    return true;
}

static void apply(int line_no, const char *key, const char *value)
{
    float f;
    int b;
    if (lower_equals(key, "enabled")) {
        if (lower_equals(value, "auto"))
            g_config.enabled = FPFC_MODE_AUTO;
        else if ((b = parse_bool(value)) >= 0)
            g_config.enabled = b ? FPFC_MODE_ON : FPFC_MODE_OFF;
        else
            LOG("config line %d: enabled must be on, off or auto, not \"%s\"", line_no, value);
    } else if (lower_equals(key, "look_speed")) {
        if (parse_float(value, &f) && f > 0.0f)
            g_config.look_speed = f;
        else
            LOG("config line %d: look_speed must be a positive number, not \"%s\"", line_no, value);
    } else if (lower_equals(key, "move_speed")) {
        if (parse_float(value, &f) && f > 0.0f)
            g_config.move_speed = f;
        else
            LOG("config line %d: move_speed must be a positive number, not \"%s\"", line_no, value);
    } else if (lower_equals(key, "invert_y")) {
        if ((b = parse_bool(value)) >= 0)
            g_config.invert_y = b;
        else
            LOG("config line %d: invert_y must be on or off, not \"%s\"", line_no, value);
    } else {
        LOG("config line %d: unknown key \"%s\"", line_no, key);
    }
}

void config_load(void)
{
    char buf[2048];
    int fd = sceKernelOpen(CONFIG_PATH, 0 /* O_RDONLY */, 0);
    if (fd < 0) {
        LOG("config: no %s, using defaults", CONFIG_PATH);
    } else {
        int n = sceKernelRead(fd, buf, sizeof(buf) - 1);
        sceKernelClose(fd);
        buf[n > 0 ? n : 0] = 0;
        int line_no = 0;
        for (char *line = buf; line;) {
            char *next = strchr(line, '\n');
            if (next)
                *next++ = 0;
            line_no++;
            char *comment = strpbrk(line, "#;");
            if (comment)
                *comment = 0;
            char *eq = strchr(line, '=');
            if (eq) {
                *eq = 0;
                apply(line_no, trim(line), trim(eq + 1));
            } else if (*trim(line)) {
                LOG("config line %d: expected key = value", line_no);
            }
            line = next;
        }
    }
    LOG("config: enabled=%s look_speed=%.1f move_speed=%.2f invert_y=%s", config_mode_name(g_config.enabled),
        g_config.look_speed, g_config.move_speed, g_config.invert_y ? "on" : "off");
}
