/*
 * Best-effort process metadata from /proc, shared by all backends.
 *
 * Privacy: the full command line can leak secrets passed as arguments, so by
 * default only the executable basename (argv[0]) is exposed. Set the
 * environment variable GPU_GRAPH_FULL_CMDLINE=1 to expose the full cmdline.
 */
#ifndef GPU_GRAPH_PROCINFO_H
#define GPU_GRAPH_PROCINFO_H

#include "json.h"

/*
 * Populate `props` (a JSON object) with metadata for `pid`:
 *   pid (always), name, user, cmdline (best-effort; absent fields omitted).
 */
void procinfo_fill(json_value *props, long pid);

/* 1 if GPU_GRAPH_FULL_CMDLINE is set to a truthy value, else 0. */
int procinfo_full_cmdline_enabled(void);

#endif /* GPU_GRAPH_PROCINFO_H */
