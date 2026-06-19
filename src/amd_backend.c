#include "amd_backend.h"

#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "json.h"
#include "log.h"
#include "procinfo.h"

/*
 * sysfs/proc path composition chains fixed-size buffers (dirent.d_name is
 * char[256]), which trips GCC's worst-case -Wformat-truncation analysis even
 * though real kernel paths are bounded well under PATH_MAX. The reads are all
 * bounded and any truncation would simply fail the subsequent open() harmlessly.
 * Silence just this check here; every other warning stays an error.
 */
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic ignored "-Wformat-truncation"
#endif

#define AMD_VENDOR_ID 0x1002
#define MAX_AMD_DEVICES 16

/* Per-device info we keep around for process attribution. */
typedef struct {
    uint32_t node_id;       /* graph node id */
    char pci_slot[32];      /* e.g. 0000:f4:00.0 */
    int render_minor;       /* renderD<minor>, or -1 if unknown */
} amd_dev;

/* ----------------------------------------------------------------------- */
/* Small sysfs readers                                                      */
/* ----------------------------------------------------------------------- */

/* Read the first line of a file, trimmed. Returns 0 on success. */
static int read_str(const char *path, char *buf, size_t cap)
{
    FILE *f = fopen(path, "rb");
    if (!f) {
        return -1;
    }
    if (!fgets(buf, (int)cap, f)) {
        fclose(f);
        return -1;
    }
    fclose(f);
    size_t len = strlen(buf);
    while (len > 0 && (buf[len - 1] == '\n' || buf[len - 1] == '\r' ||
                       buf[len - 1] == ' ')) {
        buf[--len] = '\0';
    }
    return 0;
}

static int read_u64(const char *path, unsigned long long *out)
{
    char buf[64];
    if (read_str(path, buf, sizeof(buf)) != 0) {
        return -1;
    }
    char *endp = NULL;
    unsigned long long v = strtoull(buf, &endp, 0);
    if (endp == buf) {
        return -1;
    }
    *out = v;
    return 0;
}

/* Read a "key=value\n..." uevent file and extract one key's value. */
static int read_uevent_value(const char *path, const char *key, char *out,
                             size_t cap)
{
    FILE *f = fopen(path, "rb");
    if (!f) {
        return -1;
    }
    char line[256];
    size_t klen = strlen(key);
    int found = -1;
    while (fgets(line, sizeof(line), f)) {
        if (strncmp(line, key, klen) == 0 && line[klen] == '=') {
            char *val = line + klen + 1;
            size_t len = strlen(val);
            while (len > 0 && (val[len - 1] == '\n' || val[len - 1] == '\r')) {
                val[--len] = '\0';
            }
            snprintf(out, cap, "%s", val);
            found = 0;
            break;
        }
    }
    fclose(f);
    return found;
}

/* Parse a pp_dpm_{sclk,mclk} file; return the current level's MHz (line ending
 * in '*'), or -1. Lines look like: "0: 600Mhz *". */
static long parse_current_dpm(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) {
        return -1;
    }
    char line[128];
    long mhz = -1;
    while (fgets(line, sizeof(line), f)) {
        if (strchr(line, '*')) {
            const char *colon = strchr(line, ':');
            if (colon) {
                mhz = strtol(colon + 1, NULL, 10);
            }
            break;
        }
    }
    fclose(f);
    return mhz;
}

/* ----------------------------------------------------------------------- */
/* Model name + gfx target                                                  */
/* ----------------------------------------------------------------------- */

static const char *amd_model_name(unsigned int dev_id)
{
    switch (dev_id) {
    case 0x1586: return "AMD Radeon 8060S Graphics (Strix Halo)";
    case 0x150e: return "AMD Radeon 890M (Strix Point)";
    case 0x15bf: return "AMD Radeon 780M (Phoenix)";
    case 0x15c8: return "AMD Radeon 760M (Phoenix2)";
    case 0x164d: return "AMD Radeon 780M";
    case 0x164e: return "AMD Radeon Graphics (Raphael)";
    case 0x744c: return "AMD Radeon RX 7900 XTX/XT";
    case 0x73bf: return "AMD Radeon RX 6900/6800 series";
    case 0x73ff: return "AMD Radeon RX 6600 series";
    default:     return NULL;
    }
}

/* Convert a KFD gfx_target_version (e.g. 110501) to "gfx1151". */
static void gfx_target_name(unsigned long long v, char *out, size_t cap)
{
    unsigned maj = (unsigned)(v / 10000);
    unsigned min = (unsigned)((v / 100) % 100);
    unsigned step = (unsigned)(v % 100);
    snprintf(out, cap, "gfx%u%u%u", maj, min, step);
}

/* Find a KFD GPU node matching dev_id and return its gfx_target_version. */
static unsigned long long kfd_gfx_target(const char *sysfs_root,
                                         unsigned int dev_id)
{
    char dir[512];
    snprintf(dir, sizeof(dir), "%s/class/kfd/kfd/topology/nodes", sysfs_root);
    DIR *d = opendir(dir);
    if (!d) {
        return 0;
    }
    unsigned long long result = 0;
    struct dirent *de;
    while ((de = readdir(d))) {
        if (!isdigit((unsigned char)de->d_name[0])) {
            continue;
        }
        char path[640];
        snprintf(path, sizeof(path), "%s/%s/properties", dir, de->d_name);
        FILE *f = fopen(path, "rb");
        if (!f) {
            continue;
        }
        char line[128];
        unsigned long long node_dev = 0, gfx = 0;
        while (fgets(line, sizeof(line), f)) {
            if (strncmp(line, "device_id ", 10) == 0) {
                node_dev = strtoull(line + 10, NULL, 10);
            } else if (strncmp(line, "gfx_target_version ", 19) == 0) {
                gfx = strtoull(line + 19, NULL, 10);
            }
        }
        fclose(f);
        if (node_dev == dev_id && gfx != 0) {
            result = gfx;
            break;
        }
    }
    closedir(d);
    return result;
}

/* ----------------------------------------------------------------------- */
/* hwmon                                                                    */
/* ----------------------------------------------------------------------- */

/* Locate the amdgpu hwmon directory under <device>/hwmon. 0 on success. */
static int find_hwmon(const char *device_dir, char *out, size_t cap)
{
    char hwmon_root[512];
    snprintf(hwmon_root, sizeof(hwmon_root), "%s/hwmon", device_dir);
    DIR *d = opendir(hwmon_root);
    if (!d) {
        return -1;
    }
    int found = -1;
    struct dirent *de;
    while ((de = readdir(d))) {
        if (strncmp(de->d_name, "hwmon", 5) != 0) {
            continue;
        }
        char name_path[640], name[32];
        snprintf(name_path, sizeof(name_path), "%s/%s/name", hwmon_root,
                 de->d_name);
        if (read_str(name_path, name, sizeof(name)) == 0 &&
            strcmp(name, "amdgpu") == 0) {
            snprintf(out, cap, "%s/%s", hwmon_root, de->d_name);
            found = 0;
            break;
        }
    }
    closedir(d);
    return found;
}

static void fill_hwmon(const char *device_dir, json_value *props)
{
    char hwmon[640];
    if (find_hwmon(device_dir, hwmon, sizeof(hwmon)) != 0) {
        return;
    }
    char path[768];
    unsigned long long v;

    snprintf(path, sizeof(path), "%s/temp1_input", hwmon);
    if (read_u64(path, &v) == 0) {
        json_object_set_number(props, "temp_c", (double)v / 1000.0);
    }
    /* Prefer average power; fall back to instantaneous. Microwatts -> W. */
    snprintf(path, sizeof(path), "%s/power1_average", hwmon);
    if (read_u64(path, &v) == 0 && v > 0) {
        json_object_set_number(props, "power_w", (double)v / 1e6);
    } else {
        snprintf(path, sizeof(path), "%s/power1_input", hwmon);
        if (read_u64(path, &v) == 0 && v > 0) {
            json_object_set_number(props, "power_w", (double)v / 1e6);
        }
    }
    /* sclk via hwmon freq1 (Hz -> MHz). */
    snprintf(path, sizeof(path), "%s/freq1_input", hwmon);
    if (read_u64(path, &v) == 0 && v > 0) {
        json_object_set_number(props, "clock_sm_mhz", (double)v / 1e6);
    }
}

/* ----------------------------------------------------------------------- */
/* Device enumeration                                                       */
/* ----------------------------------------------------------------------- */

/* Populate one AMD card's Device node. Returns 0 on success. */
static int fill_device(const char *sysfs_root, const char *card,
                       graph *g, amd_dev *info)
{
    char device_dir[512];
    snprintf(device_dir, sizeof(device_dir), "%s/class/drm/%s/device",
             sysfs_root, card);

    char path[640];
    unsigned long long vendor = 0;
    snprintf(path, sizeof(path), "%s/vendor", device_dir);
    if (read_u64(path, &vendor) != 0 || vendor != AMD_VENDOR_ID) {
        return -1; /* not an AMD GPU */
    }
    unsigned long long dev_id = 0;
    snprintf(path, sizeof(path), "%s/device", device_dir);
    read_u64(path, &dev_id);

    char pci_slot[32] = {0};
    snprintf(path, sizeof(path), "%s/uevent", device_dir);
    read_uevent_value(path, "PCI_SLOT_NAME", pci_slot, sizeof(pci_slot));

    char key[64];
    if (pci_slot[0]) {
        snprintf(key, sizeof(key), "gpu:amd:%s", pci_slot);
    } else {
        snprintf(key, sizeof(key), "gpu:amd:%s", card);
    }
    int created = 0;
    uint32_t id = graph_upsert_node(g, NODE_DEVICE, key, &created);
    if (id == GRAPH_INVALID_ID) {
        return -1;
    }
    json_value *p = graph_node_props(g, id);
    json_object_set_string(p, "vendor", "amd");
    json_object_set_string(p, "driver", "amdgpu");

    const char *model = amd_model_name((unsigned int)dev_id);
    if (model) {
        json_object_set_string(p, "model", model);
    } else {
        char tmp[48];
        snprintf(tmp, sizeof(tmp), "AMD GPU (0x%04x)", (unsigned int)dev_id);
        json_object_set_string(p, "model", tmp);
    }
    char devid_hex[16];
    snprintf(devid_hex, sizeof(devid_hex), "0x%04x", (unsigned int)dev_id);
    json_object_set_string(p, "pci_device_id", devid_hex);
    if (pci_slot[0]) {
        json_object_set_string(p, "pci_bus_id", pci_slot);
        /* Use the PCI slot as a stable uuid-equivalent identifier. */
        json_object_set_string(p, "uuid", pci_slot);
    }

    /* gfx target from KFD. */
    unsigned long long gfx = kfd_gfx_target(sysfs_root, (unsigned int)dev_id);
    if (gfx) {
        char gfxname[16];
        gfx_target_name(gfx, gfxname, sizeof(gfxname));
        json_object_set_string(p, "gfx_target", gfxname);
        json_object_set_number(p, "gfx_target_version", (double)gfx);
    }

    char vbios[64];
    snprintf(path, sizeof(path), "%s/vbios_version", device_dir);
    if (read_str(path, vbios, sizeof(vbios)) == 0) {
        json_object_set_string(p, "vbios_version", vbios);
    }

    /* Memory: VRAM (dedicated carve-out) + GTT (shared/unified). */
    unsigned long long vram_total = 0, vram_used = 0, gtt_total = 0,
                       gtt_used = 0;
    snprintf(path, sizeof(path), "%s/mem_info_vram_total", device_dir);
    int have_vram = read_u64(path, &vram_total) == 0;
    snprintf(path, sizeof(path), "%s/mem_info_vram_used", device_dir);
    read_u64(path, &vram_used);
    snprintf(path, sizeof(path), "%s/mem_info_gtt_total", device_dir);
    int have_gtt = read_u64(path, &gtt_total) == 0;
    snprintf(path, sizeof(path), "%s/mem_info_gtt_used", device_dir);
    read_u64(path, &gtt_used);

    if (have_vram) {
        json_object_set_number(p, "vram_total_bytes", (double)vram_total);
        json_object_set_number(p, "vram_used_bytes", (double)vram_used);
        json_object_set_number(p, "mem_total_bytes", (double)vram_total);
        json_object_set_number(p, "mem_used_bytes", (double)vram_used);
        json_object_set_number(p, "mem_free_bytes",
                               (double)(vram_total - vram_used));
    }
    if (have_gtt) {
        json_object_set_number(p, "gtt_total_bytes", (double)gtt_total);
        json_object_set_number(p, "gtt_used_bytes", (double)gtt_used);
    }
    /* APU heuristic: shared GTT dwarfs the dedicated VRAM carve-out. */
    if (have_vram && have_gtt && gtt_total > vram_total) {
        json_object_set_bool(p, "is_apu", 1);
    }

    /* Utilization. */
    unsigned long long busy = 0;
    snprintf(path, sizeof(path), "%s/gpu_busy_percent", device_dir);
    if (read_u64(path, &busy) == 0) {
        json_object_set_number(p, "util_gpu_pct", (double)busy);
    }

    /* Current memory clock from DPM table (hwmon freq1 is sclk). */
    snprintf(path, sizeof(path), "%s/pp_dpm_mclk", device_dir);
    long mclk = parse_current_dpm(path);
    if (mclk > 0) {
        json_object_set_number(p, "clock_mem_mhz", (double)mclk);
    }
    snprintf(path, sizeof(path), "%s/current_link_speed", device_dir);
    char link[32];
    if (read_str(path, link, sizeof(link)) == 0 && link[0]) {
        json_object_set_string(p, "pcie_link_speed", link);
    }

    fill_hwmon(device_dir, p);
    json_object_set_string(p, "source", "sysfs");

    info->node_id = id;
    info->render_minor = -1;
    snprintf(info->pci_slot, sizeof(info->pci_slot), "%s", pci_slot);
    return 0;
}

/* Map renderD<minor> nodes to AMD devices by PCI slot. */
static void map_render_minors(const char *sysfs_root, amd_dev *devs, int ndev)
{
    char dir[512];
    snprintf(dir, sizeof(dir), "%s/class/drm", sysfs_root);
    DIR *d = opendir(dir);
    if (!d) {
        return;
    }
    struct dirent *de;
    while ((de = readdir(d))) {
        if (strncmp(de->d_name, "renderD", 7) != 0) {
            continue;
        }
        int minor = atoi(de->d_name + 7);
        char uevent[640], slot[32] = {0};
        snprintf(uevent, sizeof(uevent), "%s/%s/device/uevent", dir,
                 de->d_name);
        if (read_uevent_value(uevent, "PCI_SLOT_NAME", slot, sizeof(slot)) !=
            0) {
            continue;
        }
        for (int i = 0; i < ndev; i++) {
            if (strcmp(devs[i].pci_slot, slot) == 0) {
                devs[i].render_minor = minor;
            }
        }
    }
    closedir(d);
}

static int enumerate_internal(const char *sysfs_root, graph *g, amd_dev *devs,
                              int max_devs)
{
    char dir[512];
    snprintf(dir, sizeof(dir), "%s/class/drm", sysfs_root);
    DIR *d = opendir(dir);
    if (!d) {
        return 0;
    }
    int n = 0;
    struct dirent *de;
    while ((de = readdir(d)) && n < max_devs) {
        /* Match card<digits> exactly (skip card0-DP-1 connector entries). */
        if (strncmp(de->d_name, "card", 4) != 0) {
            continue;
        }
        const char *suffix = de->d_name + 4;
        if (!*suffix) {
            continue;
        }
        int only_digits = 1;
        for (const char *c = suffix; *c; c++) {
            if (!isdigit((unsigned char)*c)) {
                only_digits = 0;
                break;
            }
        }
        if (!only_digits) {
            continue;
        }
        amd_dev info;
        memset(&info, 0, sizeof(info));
        if (fill_device(sysfs_root, de->d_name, g, &info) == 0) {
            devs[n++] = info;
        }
    }
    closedir(d);
    map_render_minors(sysfs_root, devs, n);
    return n;
}

int amd_enumerate_devices(const char *sysfs_root, graph *g)
{
    amd_dev devs[MAX_AMD_DEVICES];
    return enumerate_internal(sysfs_root, g, devs, MAX_AMD_DEVICES);
}

/* ----------------------------------------------------------------------- */
/* Process attribution                                                      */
/* ----------------------------------------------------------------------- */

/* Parse a DRM fdinfo "drm-memory-vram:\t N KiB" line value into bytes. */
static unsigned long long parse_drm_mem(const char *value)
{
    char *endp = NULL;
    double n = strtod(value, &endp);
    while (*endp == ' ') {
        endp++;
    }
    double scale = 1.0;
    if (strncmp(endp, "KiB", 3) == 0) {
        scale = 1024.0;
    } else if (strncmp(endp, "MiB", 3) == 0) {
        scale = 1024.0 * 1024.0;
    } else if (strncmp(endp, "GiB", 3) == 0) {
        scale = 1024.0 * 1024.0 * 1024.0;
    }
    return (unsigned long long)(n * scale);
}

/* Read VRAM bytes for a process from a render fd's fdinfo. 0 if unavailable. */
static unsigned long long fdinfo_vram(const char *proc_root, long pid, int fd)
{
    char path[128];
    snprintf(path, sizeof(path), "%s/%ld/fdinfo/%d", proc_root, pid, fd);
    FILE *f = fopen(path, "rb");
    if (!f) {
        return 0;
    }
    char line[256];
    unsigned long long vram = 0;
    while (fgets(line, sizeof(line), f)) {
        if (strncmp(line, "drm-memory-vram:", 16) == 0) {
            vram = parse_drm_mem(line + 16);
            break;
        }
    }
    fclose(f);
    return vram;
}

/* Attach a process to a device with compute/graphics allocation nodes. */
static void attach_amd_process(graph *g, const char *proc_root, long pid,
                               const amd_dev *dev, int fd, int via_kfd)
{
    char key[96];
    snprintf(key, sizeof(key), "proc:%ld", pid);
    int created = 0;
    uint32_t proc_id = graph_upsert_node(g, NODE_PROCESS, key, &created);
    if (proc_id == GRAPH_INVALID_ID) {
        return;
    }
    if (created) {
        procinfo_fill(graph_node_props(g, proc_id), pid);
    }
    graph_add_edge_unique(g, EDGE_RUNS_ON, proc_id, dev->node_id);

    const char *kind = via_kfd ? "compute" : "graphics";
    snprintf(key, sizeof(key), "alloc:%ld:%s:%s", pid, dev->pci_slot, kind);
    uint32_t alloc_id = graph_upsert_node(g, NODE_ALLOCATION, key, &created);
    if (alloc_id == GRAPH_INVALID_ID) {
        return;
    }
    json_value *ap = graph_node_props(g, alloc_id);
    json_object_set_string(ap, "kind", kind);
    if (fd >= 0) {
        unsigned long long vram = fdinfo_vram(proc_root, pid, fd);
        if (vram > 0) {
            json_object_set_number(ap, "bytes", (double)vram);
        }
    }
    graph_add_edge_unique(g, EDGE_ALLOCATES, proc_id, alloc_id);
    graph_add_edge_unique(g, EDGE_LOCATED_ON, alloc_id, dev->node_id);
}

/* Scan /proc for processes holding AMD render or kfd file descriptors. */
static void scan_processes(const char *proc_root, graph *g, amd_dev *devs,
                           int ndev)
{
    if (ndev <= 0) {
        return;
    }
    DIR *pd = opendir(proc_root);
    if (!pd) {
        return;
    }
    struct dirent *pe;
    while ((pe = readdir(pd))) {
        if (!isdigit((unsigned char)pe->d_name[0])) {
            continue;
        }
        long pid = strtol(pe->d_name, NULL, 10);
        char fddir[256];
        snprintf(fddir, sizeof(fddir), "%s/%ld/fd", proc_root, pid);
        DIR *fdd = opendir(fddir);
        if (!fdd) {
            continue;
        }
        int via_kfd = 0;
        struct dirent *fe;
        while ((fe = readdir(fdd))) {
            if (!isdigit((unsigned char)fe->d_name[0])) {
                continue;
            }
            char link[256], target[256];
            snprintf(link, sizeof(link), "%s/%s", fddir, fe->d_name);
            ssize_t r = readlink(link, target, sizeof(target) - 1);
            if (r < 0) {
                continue;
            }
            target[r] = '\0';
            if (strcmp(target, "/dev/kfd") == 0) {
                via_kfd = 1;
                continue;
            }
            const char *rd = strstr(target, "/dev/dri/renderD");
            if (rd) {
                int minor = atoi(rd + strlen("/dev/dri/renderD"));
                int fd = atoi(fe->d_name);
                for (int i = 0; i < ndev; i++) {
                    if (devs[i].render_minor == minor) {
                        attach_amd_process(g, proc_root, pid, &devs[i], fd, 0);
                    }
                }
            }
        }
        closedir(fdd);
        /* A kfd handle without a specific render node: attribute to the sole
         * AMD device if there is exactly one. */
        if (via_kfd && ndev == 1) {
            attach_amd_process(g, proc_root, pid, &devs[0], -1, 1);
        }
    }
    closedir(pd);
}

int amd_populate_with_roots(const char *sysfs_root, const char *proc_root,
                            graph *g)
{
    amd_dev devs[MAX_AMD_DEVICES];
    int n = enumerate_internal(sysfs_root, g, devs, MAX_AMD_DEVICES);
    log_debug("amd: %d device(s) from %s", n, sysfs_root);
    if (n > 0) {
        scan_processes(proc_root, g, devs, n);
    }
    return 0;
}

/* ----------------------------------------------------------------------- */
/* Registered backend                                                       */
/* ----------------------------------------------------------------------- */

static int amd_probe(void)
{
    /* Usable if at least one DRM card reports the AMD PCI vendor. */
    DIR *d = opendir("/sys/class/drm");
    if (!d) {
        return 0;
    }
    int found = 0;
    struct dirent *de;
    while ((de = readdir(d))) {
        if (strncmp(de->d_name, "card", 4) != 0 || !isdigit((unsigned char)de->d_name[4])) {
            continue;
        }
        char path[256];
        unsigned long long vendor = 0;
        snprintf(path, sizeof(path), "/sys/class/drm/%s/device/vendor",
                 de->d_name);
        if (read_u64(path, &vendor) == 0 && vendor == AMD_VENDOR_ID) {
            found = 1;
            break;
        }
    }
    closedir(d);
    return found;
}

static int amd_populate(graph *g)
{
    return amd_populate_with_roots("/sys", "/proc", g);
}

const gpu_backend amd_sysfs_backend = {
    .name = "amd-sysfs",
    .probe = amd_probe,
    .populate = amd_populate,
};
