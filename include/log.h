/*
 * Diagnostic logging. Output goes to stderr ONLY — stdout is reserved
 * exclusively for the MCP stdio transport. Verbosity is controlled by the
 * GPU_GRAPH_LOG environment variable (error|warn|info|debug|trace) or by
 * log_set_level().
 */
#ifndef GPU_GRAPH_LOG_H
#define GPU_GRAPH_LOG_H

typedef enum {
    LOG_ERROR = 0,
    LOG_WARN,
    LOG_INFO,
    LOG_DEBUG,
    LOG_TRACE
} log_level;

void log_init_from_env(void);
void log_set_level(log_level level);
log_level log_get_level(void);

void log_emit(log_level level, const char *fmt, ...)
    __attribute__((format(printf, 2, 3)));

#define log_error(...) log_emit(LOG_ERROR, __VA_ARGS__)
#define log_warn(...) log_emit(LOG_WARN, __VA_ARGS__)
#define log_info(...) log_emit(LOG_INFO, __VA_ARGS__)
#define log_debug(...) log_emit(LOG_DEBUG, __VA_ARGS__)
#define log_trace(...) log_emit(LOG_TRACE, __VA_ARGS__)

#endif /* GPU_GRAPH_LOG_H */
