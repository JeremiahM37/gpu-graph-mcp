/* Unit tests for the /proc process-metadata reader.
 *
 * The env-toggle checks are portable; the /proc checks use the test's own
 * live process as the fixture and are Linux-only (macOS has no /proc). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "json.h"
#include "procinfo.h"

static int g_failures = 0;
static int g_checks = 0;

#define CHECK(cond)                                                       \
    do {                                                                  \
        g_checks++;                                                       \
        if (!(cond)) {                                                    \
            g_failures++;                                                 \
            fprintf(stderr, "  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        }                                                                 \
    } while (0)

int main(void)
{
    /* --- GPU_GRAPH_FULL_CMDLINE truthiness table --------------------------- */
    unsetenv("GPU_GRAPH_FULL_CMDLINE");
    CHECK(procinfo_full_cmdline_enabled() == 0);
    setenv("GPU_GRAPH_FULL_CMDLINE", "", 1);
    CHECK(procinfo_full_cmdline_enabled() == 0);
    setenv("GPU_GRAPH_FULL_CMDLINE", "0", 1);
    CHECK(procinfo_full_cmdline_enabled() == 0);
    setenv("GPU_GRAPH_FULL_CMDLINE", "false", 1);
    CHECK(procinfo_full_cmdline_enabled() == 0);
    setenv("GPU_GRAPH_FULL_CMDLINE", "1", 1);
    CHECK(procinfo_full_cmdline_enabled() == 1);
    setenv("GPU_GRAPH_FULL_CMDLINE", "true", 1);
    CHECK(procinfo_full_cmdline_enabled() == 1);
    unsetenv("GPU_GRAPH_FULL_CMDLINE");

    /* --- NULL props must be a safe no-op ----------------------------------- */
    procinfo_fill(NULL, 1);

#ifdef __linux__
    /* --- Live-process fixture: this test's own pid ------------------------- */
    long self = (long)getpid();
    json_value *p = json_new_object();
    procinfo_fill(p, self);
    CHECK(json_as_number(json_object_get(p, "pid"), -1) == (double)self);
    CHECK(json_as_number(json_object_get(p, "uid"), -1) == (double)getuid());
    const char *name = json_as_string(json_object_get(p, "name"));
    CHECK(name && strcmp(name, "test_procinfo") == 0);
    /* Privacy default: cmdline is the argv[0] basename, no path, no args. */
    const char *cmd = json_as_string(json_object_get(p, "cmdline"));
    CHECK(cmd && strcmp(cmd, "test_procinfo") == 0);
    CHECK(cmd && strchr(cmd, '/') == NULL);
    json_free(p);

    /* Opt-in full cmdline includes the invocation path. */
    setenv("GPU_GRAPH_FULL_CMDLINE", "1", 1);
    json_value *full = json_new_object();
    procinfo_fill(full, self);
    const char *fcmd = json_as_string(json_object_get(full, "cmdline"));
    CHECK(fcmd && strstr(fcmd, "test_procinfo") != NULL);
    CHECK(fcmd && strlen(fcmd) >= strlen("test_procinfo"));
    json_free(full);
    unsetenv("GPU_GRAPH_FULL_CMDLINE");

    /* --- Nonexistent pid: only "pid" is set, nothing invented -------------- */
    json_value *gone = json_new_object();
    procinfo_fill(gone, 999999999L);
    CHECK(json_as_number(json_object_get(gone, "pid"), -1) == 999999999.0);
    CHECK(json_object_get(gone, "name") == NULL);
    CHECK(json_object_get(gone, "user") == NULL);
    CHECK(json_object_get(gone, "cmdline") == NULL);
    json_free(gone);
#endif

    printf("procinfo tests: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
