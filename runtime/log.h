/* Manhunt 2: Reborn - error logging.
 *
 * Every subsystem logs through here. Logs go to stderr and to
 * manhunt2reborn.log next to the executable, so a crash on a user machine
 * still leaves evidence behind.
 */
#ifndef M2R_LOG_H
#define M2R_LOG_H

#include <stdarg.h>

enum {
    LOG_TRACE = 0,
    LOG_DEBUG = 1,
    LOG_INFO  = 2,
    LOG_WARN  = 3,
    LOG_ERROR = 4,
    LOG_FATAL = 5
};

#ifdef __cplusplus
extern "C" {
#endif

void log_open(const char* path);
void log_close(void);
void log_set_level(int level);
int  log_level(void);
void log_write(int level, const char* fmt, ...);
void log_write_v(int level, const char* fmt, va_list ap);

/* Rate limited diagnostics: emits at most `limit` messages for a given tag. */
int  log_ratelimit(const char* tag, int limit);

#ifdef __cplusplus
}
#endif

#define LOGT(...) log_write(LOG_TRACE, __VA_ARGS__)
#define LOGD(...) log_write(LOG_DEBUG, __VA_ARGS__)
#define LOGI(...) log_write(LOG_INFO,  __VA_ARGS__)
#define LOGW(...) log_write(LOG_WARN,  __VA_ARGS__)
#define LOGE(...) log_write(LOG_ERROR, __VA_ARGS__)
#define LOGF(...) log_write(LOG_FATAL, __VA_ARGS__)

#endif /* M2R_LOG_H */
