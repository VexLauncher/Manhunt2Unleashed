#include "log.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static FILE* g_file = NULL;
static int   g_level = LOG_INFO;
static int   g_ratelimit_counts[64];
static const char* g_ratelimit_tags[64];
static int   g_ratelimit_used = 0;

static const char* level_name(int level)
{
    switch (level) {
    case LOG_TRACE: return "TRACE";
    case LOG_DEBUG: return "DEBUG";
    case LOG_INFO:  return "INFO ";
    case LOG_WARN:  return "WARN ";
    case LOG_ERROR: return "ERROR";
    case LOG_FATAL: return "FATAL";
    default:        return "?????";
    }
}

extern "C" void log_open(const char* path)
{
    if (g_file) return;
    g_file = fopen(path, "w");
    if (g_file) {
        time_t now = time(NULL);
        struct tm tmv;
#ifdef _WIN32
        localtime_s(&tmv, &now);
#else
        localtime_r(&now, &tmv);
#endif
        fprintf(g_file, "Manhunt 2: Reborn log - %04d-%02d-%02d %02d:%02d:%02d\n",
                tmv.tm_year + 1900, tmv.tm_mon + 1, tmv.tm_mday,
                tmv.tm_hour, tmv.tm_min, tmv.tm_sec);
        fflush(g_file);
    }
}

extern "C" void log_close(void)
{
    if (g_file) {
        fclose(g_file);
        g_file = NULL;
    }
}

extern "C" void log_set_level(int level) { g_level = level; }
extern "C" int  log_level(void)          { return g_level; }

extern "C" void log_write_v(int level, const char* fmt, va_list ap)
{
    char buf[2048];
    va_list copy;
    if (level < g_level) return;

    va_copy(copy, ap);
    vsnprintf(buf, sizeof(buf), fmt, copy);
    va_end(copy);

    fprintf(stderr, "[%s] %s\n", level_name(level), buf);
    if (g_file) {
        fprintf(g_file, "[%s] %s\n", level_name(level), buf);
        fflush(g_file);
    }
}

extern "C" void log_write(int level, const char* fmt, ...)
{
    va_list ap;
    if (level < g_level) return;
    va_start(ap, fmt);
    log_write_v(level, fmt, ap);
    va_end(ap);
}

extern "C" int log_ratelimit(const char* tag, int limit)
{
    for (int i = 0; i < g_ratelimit_used; i++) {
        if (g_ratelimit_tags[i] == tag) {
            return ++g_ratelimit_counts[i] <= limit;
        }
    }
    if (g_ratelimit_used < 64) {
        g_ratelimit_tags[g_ratelimit_used] = tag;
        g_ratelimit_counts[g_ratelimit_used] = 1;
        g_ratelimit_used++;
        return 1 <= limit;
    }
    return 0;
}
