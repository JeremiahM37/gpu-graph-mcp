#include "procinfo.h"

#include <pwd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

/* Read up to cap-1 bytes of a (small) /proc file into buf; NUL-terminate.
 * Returns the number of bytes read, or -1 on failure. The raw bytes are kept
 * verbatim (cmdline uses embedded NULs as argument separators). */
static ssize_t read_proc_file(const char *path, char *buf, size_t cap)
{
    FILE *f = fopen(path, "rb");
    if (!f) {
        return -1;
    }
    size_t n = fread(buf, 1, cap - 1, f);
    fclose(f);
    buf[n] = '\0';
    return (ssize_t)n;
}

int procinfo_full_cmdline_enabled(void)
{
    const char *env = getenv("GPU_GRAPH_FULL_CMDLINE");
    if (!env || !*env) {
        return 0;
    }
    return !(strcmp(env, "0") == 0 || strcmp(env, "false") == 0);
}

static const char *basename_of(const char *path)
{
    const char *slash = strrchr(path, '/');
    return slash ? slash + 1 : path;
}

void procinfo_fill(json_value *props, long pid)
{
    if (!props) {
        return;
    }
    json_object_set_number(props, "pid", (double)pid);

    char path[64];
    char buf[4096];

    /* name: /proc/<pid>/comm (kernel thread name, <= 16 chars, has trailing \n) */
    snprintf(path, sizeof(path), "/proc/%ld/comm", pid);
    if (read_proc_file(path, buf, sizeof(buf)) > 0) {
        size_t len = strlen(buf);
        while (len > 0 && (buf[len - 1] == '\n' || buf[len - 1] == '\r')) {
            buf[--len] = '\0';
        }
        if (len > 0) {
            json_object_set_string(props, "name", buf);
        }
    }

    /* cmdline: NUL-separated argv. */
    snprintf(path, sizeof(path), "/proc/%ld/cmdline", pid);
    ssize_t n = read_proc_file(path, buf, sizeof(buf));
    if (n > 0) {
        if (procinfo_full_cmdline_enabled()) {
            /* Join args with spaces, replacing the NUL separators. */
            for (ssize_t i = 0; i < n; i++) {
                if (buf[i] == '\0') {
                    buf[i] = ' ';
                }
            }
            size_t len = strlen(buf);
            while (len > 0 && buf[len - 1] == ' ') {
                buf[--len] = '\0';
            }
            if (len > 0) {
                json_object_set_string(props, "cmdline", buf);
            }
        } else {
            /* argv[0] basename only. */
            json_object_set_string(props, "cmdline", basename_of(buf));
        }
    }

    /* user: owner of the /proc/<pid> directory. */
    snprintf(path, sizeof(path), "/proc/%ld", pid);
    struct stat st;
    if (stat(path, &st) == 0) {
        json_object_set_number(props, "uid", (double)st.st_uid);
        struct passwd *pw = getpwuid(st.st_uid);
        if (pw && pw->pw_name) {
            json_object_set_string(props, "user", pw->pw_name);
        }
    }
}
