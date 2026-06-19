/*
 * AMD backend. Reads device state directly from sysfs/hwmon and the KFD
 * topology — deliberately NOT relying on amd-smi, which returns N/A for
 * power/clock/memory on Strix Halo (gfx1151) APUs (ROCm #6035). The data the
 * kernel exposes is correct; we read it at the source.
 *
 * Device enumeration is parameterized by a sysfs root so captured snapshots can
 * drive it in tests. Process attribution (scanning /proc fd links + DRM fdinfo)
 * is parameterized by a proc root.
 */
#ifndef GPU_GRAPH_AMD_BACKEND_H
#define GPU_GRAPH_AMD_BACKEND_H

#include "backend.h"
#include "graph.h"

/* Enumerate AMD Device nodes from `sysfs_root` (e.g. "/sys"). Returns the
 * number of AMD devices found, or -1 on error. */
int amd_enumerate_devices(const char *sysfs_root, graph *g);

/* Full population: devices from sysfs_root + process/allocation attribution
 * from proc_root (e.g. "/proc"). Returns 0 on success. */
int amd_populate_with_roots(const char *sysfs_root, const char *proc_root,
                            graph *g);

extern const gpu_backend amd_sysfs_backend;

#endif /* GPU_GRAPH_AMD_BACKEND_H */
