#include "smi_backend.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "json.h"
#include "log.h"
#include "nvml_backend.h" /* to ask whether NVML already covers NVIDIA */
#include "procinfo.h"

/* --query-gpu column order (must match the popen command below). */
enum {
    GPU_INDEX, GPU_UUID, GPU_NAME, GPU_PCI, GPU_DRIVER,
    GPU_MEM_TOTAL, GPU_MEM_USED, GPU_MEM_FREE, GPU_UTIL, GPU_TEMP,
    GPU_POWER, GPU_POWER_LIMIT, GPU_CLOCK_SM, GPU_CLOCK_MEM,
    GPU_FIELD_COUNT
};
#define GPU_QUERY \
    "index,uuid,name,pci.bus_id,driver_version," \
    "memory.total,memory.used,memory.free,utilization.gpu,temperature.gpu," \
    "power.draw,enforced.power.limit,clocks.sm,clocks.mem"

enum { APP_PID, APP_NAME, APP_USED_MEM, APP_UUID, APP_FIELD_COUNT };
#define APP_QUERY "pid,process_name,used_gpu_memory,gpu_uuid"

#define MIB (1024.0 * 1024.0)

static char *trim(char *s)
{
    while (*s == ' ' || *s == '\t') {
        s++;
    }
    size_t len = strlen(s);
    while (len > 0 && (s[len - 1] == ' ' || s[len - 1] == '\t' ||
                       s[len - 1] == '\r' || s[len - 1] == '\n')) {
        s[--len] = '\0';
    }
    return s;
}

/* nvidia-smi renders missing values as these tokens. */
static int is_na(const char *s)
{
    return !s || !*s || strcmp(s, "[N/A]") == 0 ||
           strcmp(s, "[Not Supported]") == 0 ||
           strcmp(s, "[Not Available]") == 0 || strcmp(s, "N/A") == 0;
}

/* Split a CSV line in place into trimmed field pointers. Returns field count. */
static int split_csv(char *line, char **fields, int max)
{
    int n = 0;
    char *p = line;
    while (n < max) {
        char *comma = strchr(p, ',');
        if (comma) {
            *comma = '\0';
        }
        fields[n++] = trim(p);
        if (!comma) {
            break;
        }
        p = comma + 1;
    }
    return n;
}

static void set_num_if(json_value *o, const char *key, const char *field,
                       double scale)
{
    if (!is_na(field)) {
        json_object_set_number(o, key, strtod(field, NULL) * scale);
    }
}

static void set_str_if(json_value *o, const char *key, const char *field)
{
    if (!is_na(field)) {
        json_object_set_string(o, key, field);
    }
}

int smi_parse_devices(const char *csv, graph *g)
{
    if (!csv || !g) {
        return -1;
    }
    char *copy = strdup(csv);
    if (!copy) {
        return -1;
    }
    char *save = NULL;
    for (char *line = strtok_r(copy, "\n", &save); line;
         line = strtok_r(NULL, "\n", &save)) {
        if (!*trim(line)) {
            continue;
        }
        char *f[GPU_FIELD_COUNT];
        int n = split_csv(line, f, GPU_FIELD_COUNT);
        if (n < GPU_FIELD_COUNT) {
            log_debug("smi: skipping short gpu line (%d fields)", n);
            continue;
        }
        char key[128];
        if (!is_na(f[GPU_UUID])) {
            snprintf(key, sizeof(key), "gpu:%s", f[GPU_UUID]);
        } else {
            snprintf(key, sizeof(key), "gpu:nvidia:%s", f[GPU_INDEX]);
        }
        int created = 0;
        uint32_t id = graph_upsert_node(g, NODE_DEVICE, key, &created);
        if (id == GRAPH_INVALID_ID) {
            continue;
        }
        json_value *p = graph_node_props(g, id);
        json_object_set_string(p, "vendor", "nvidia");
        set_num_if(p, "index", f[GPU_INDEX], 1);
        set_str_if(p, "uuid", f[GPU_UUID]);
        set_str_if(p, "model", f[GPU_NAME]);
        set_str_if(p, "pci_bus_id", f[GPU_PCI]);
        set_str_if(p, "driver_version", f[GPU_DRIVER]);
        set_num_if(p, "mem_total_bytes", f[GPU_MEM_TOTAL], MIB);
        set_num_if(p, "mem_used_bytes", f[GPU_MEM_USED], MIB);
        set_num_if(p, "mem_free_bytes", f[GPU_MEM_FREE], MIB);
        set_num_if(p, "util_gpu_pct", f[GPU_UTIL], 1);
        set_num_if(p, "temp_c", f[GPU_TEMP], 1);
        set_num_if(p, "power_w", f[GPU_POWER], 1);
        set_num_if(p, "power_limit_w", f[GPU_POWER_LIMIT], 1);
        set_num_if(p, "clock_sm_mhz", f[GPU_CLOCK_SM], 1);
        set_num_if(p, "clock_mem_mhz", f[GPU_CLOCK_MEM], 1);
        json_object_set_string(p, "source", "nvidia-smi");
    }
    free(copy);
    return 0;
}

int smi_parse_procs(const char *csv, graph *g)
{
    if (!csv || !g) {
        return -1;
    }
    char *copy = strdup(csv);
    if (!copy) {
        return -1;
    }
    char *save = NULL;
    for (char *line = strtok_r(copy, "\n", &save); line;
         line = strtok_r(NULL, "\n", &save)) {
        if (!*trim(line)) {
            continue;
        }
        char *f[APP_FIELD_COUNT];
        int n = split_csv(line, f, APP_FIELD_COUNT);
        if (n < APP_FIELD_COUNT || is_na(f[APP_PID]) || is_na(f[APP_UUID])) {
            continue;
        }
        long pid = strtol(f[APP_PID], NULL, 10);
        char key[128];
        snprintf(key, sizeof(key), "gpu:%s", f[APP_UUID]);
        int created = 0;
        uint32_t dev_id = graph_upsert_node(g, NODE_DEVICE, key, &created);
        if (dev_id == GRAPH_INVALID_ID) {
            continue;
        }

        snprintf(key, sizeof(key), "proc:%ld", pid);
        uint32_t proc_id = graph_upsert_node(g, NODE_PROCESS, key, &created);
        if (proc_id == GRAPH_INVALID_ID) {
            continue;
        }
        if (created) {
            procinfo_fill(graph_node_props(g, proc_id), pid);
            /* If /proc had no name (e.g. container view), fall back to the
             * name nvidia-smi reported. */
            if (!is_na(f[APP_NAME]) &&
                !json_object_get(graph_node_props(g, proc_id), "name")) {
                json_object_set_string(graph_node_props(g, proc_id), "name",
                                       f[APP_NAME]);
            }
        }
        graph_add_edge_unique(g, EDGE_RUNS_ON, proc_id, dev_id);

        snprintf(key, sizeof(key), "alloc:%ld:%s:compute", pid, f[APP_UUID]);
        uint32_t alloc_id = graph_upsert_node(g, NODE_ALLOCATION, key, &created);
        if (alloc_id == GRAPH_INVALID_ID) {
            continue;
        }
        json_value *ap = graph_node_props(g, alloc_id);
        json_object_set_string(ap, "kind", "compute");
        set_num_if(ap, "bytes", f[APP_USED_MEM], MIB);
        graph_add_edge_unique(g, EDGE_ALLOCATES, proc_id, alloc_id);
        graph_add_edge_unique(g, EDGE_LOCATED_ON, alloc_id, dev_id);
    }
    free(copy);
    return 0;
}

/* ----------------------------------------------------------------------- */
/* popen plumbing + backend registration                                    */
/* ----------------------------------------------------------------------- */

/* Never buffer more than this much command output. Even absurd multi-GPU CSV
 * dumps are a few KiB; anything approaching the cap is a runaway or hostile
 * command, not data worth parsing. */
#define RUN_CAPTURE_MAX (4u * 1024 * 1024)

/* Read all of a command's stdout into a heap string (caller frees). NULL on
 * failure, if the command exits non-zero (its output is not trustworthy
 * CSV), or if the output exceeds RUN_CAPTURE_MAX. */
static char *run_capture(const char *cmd)
{
    FILE *fp = popen(cmd, "r");
    if (!fp) {
        return NULL;
    }
    size_t cap = 4096, len = 0;
    char *buf = malloc(cap);
    if (!buf) {
        pclose(fp);
        return NULL;
    }
    size_t r;
    char chunk[1024];
    while ((r = fread(chunk, 1, sizeof(chunk), fp)) > 0) {
        if (len + r + 1 > RUN_CAPTURE_MAX) {
            log_warn("smi: output exceeded %u bytes, discarding: %s",
                     RUN_CAPTURE_MAX, cmd);
            free(buf);
            pclose(fp);
            return NULL;
        }
        if (len + r + 1 > cap) {
            while (len + r + 1 > cap) {
                cap *= 2;
            }
            char *grown = realloc(buf, cap);
            if (!grown) {
                free(buf);
                pclose(fp);
                return NULL;
            }
            buf = grown;
        }
        memcpy(buf + len, chunk, r);
        len += r;
    }
    buf[len] = '\0';
    int rc = pclose(fp);
    if (rc != 0) {
        /* Whatever a failing nvidia-smi printed is not the CSV we asked for;
         * parsing it would fabricate graph nodes from error text. */
        log_debug("smi: command exited non-zero (%d), discarding output: %s",
                  rc, cmd);
        free(buf);
        return NULL;
    }
    return buf;
}

static int command_on_path(const char *name)
{
    const char *path = getenv("PATH");
    if (!path) {
        return 0;
    }
    char *copy = strdup(path);
    if (!copy) {
        return 0;
    }
    int found = 0;
    char *save = NULL;
    for (char *dir = strtok_r(copy, ":", &save); dir;
         dir = strtok_r(NULL, ":", &save)) {
        char full[1024];
        int w = snprintf(full, sizeof(full), "%s/%s", dir, name);
        if (w < 0 || (size_t)w >= sizeof(full)) {
            /* Truncated path would be checked against the wrong file. */
            continue;
        }
        if (access(full, X_OK) == 0) {
            found = 1;
            break;
        }
    }
    free(copy);
    return found;
}

static int smi_probe(void)
{
    /* Only act when NVML did not already cover NVIDIA, to avoid double count. */
    if (nvidia_nvml_backend.probe && nvidia_nvml_backend.probe()) {
        return 0;
    }
    return command_on_path("nvidia-smi");
}

static int smi_populate(graph *g)
{
    char *dev_csv = run_capture(
        "nvidia-smi --query-gpu=" GPU_QUERY " --format=csv,noheader,nounits "
        "2>/dev/null");
    if (dev_csv) {
        smi_parse_devices(dev_csv, g);
        free(dev_csv);
    }
    char *app_csv = run_capture(
        "nvidia-smi --query-compute-apps=" APP_QUERY
        " --format=csv,noheader,nounits 2>/dev/null");
    if (app_csv) {
        smi_parse_procs(app_csv, g);
        free(app_csv);
    }
    return 0;
}

const gpu_backend nvidia_smi_backend = {
    .name = "nvidia-smi",
    .probe = smi_probe,
    .populate = smi_populate,
};
