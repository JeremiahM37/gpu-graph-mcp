#include "log.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static log_level g_level = LOG_INFO;

static const char *level_name(log_level level)
{
    switch (level) {
    case LOG_ERROR: return "ERROR";
    case LOG_WARN:  return "WARN";
    case LOG_INFO:  return "INFO";
    case LOG_DEBUG: return "DEBUG";
    case LOG_TRACE: return "TRACE";
    default:        return "?";
    }
}

void log_set_level(log_level level) { g_level = level; }
log_level log_get_level(void) { return g_level; }

void log_init_from_env(void)
{
    const char *env = getenv("GPU_GRAPH_LOG");
    if (!env || !*env) {
        return;
    }
    if (strcmp(env, "error") == 0) {
        g_level = LOG_ERROR;
    } else if (strcmp(env, "warn") == 0) {
        g_level = LOG_WARN;
    } else if (strcmp(env, "info") == 0) {
        g_level = LOG_INFO;
    } else if (strcmp(env, "debug") == 0) {
        g_level = LOG_DEBUG;
    } else if (strcmp(env, "trace") == 0) {
        g_level = LOG_TRACE;
    }
}

void log_emit(log_level level, const char *fmt, ...)
{
    if (level > g_level) {
        return;
    }
    fprintf(stderr, "[gpu-graph-mcp] %-5s ", level_name(level));
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
    fflush(stderr);
}
