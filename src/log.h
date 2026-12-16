#pragma once

// Log lines go to /data/beatsaber/fpfc.log (truncated at plugin load; read over FTP).
// Every line is tagged [FPFC]. Call log_open() once before logging.
void log_open(void);
void log_line(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

#define LOG(fmt, ...) log_line("[FPFC] " fmt "\n", ##__VA_ARGS__)

#if FPFC_DEBUG
#define LOGD(fmt, ...) log_line("[FPFC][dbg] " fmt "\n", ##__VA_ARGS__)
#else
#define LOGD(fmt, ...) ((void)0)
#endif

void notify(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
