// SPDX-License-Identifier: Apache-2.0
#include <hardware/memtrack.h>

#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MALI_CONTEXTS "/proc/mali/ctx"

// FG95 kbase reports pages; the stock m7332 HAL shifts each count by 12.
enum { MALI_PAGE_BYTES = 4096 };

static int add_context(const char *name, size_t *total) {
    char path[sizeof(MALI_CONTEXTS "//memory_current") + NAME_MAX];
    snprintf(path, sizeof(path), MALI_CONTEXTS "/%s/memory_current", name);
    FILE *file = fopen(path, "re");
    if (!file) {
        // The context can disappear between readdir and fopen.
        return errno == ENOENT ? 0 : -errno;
    }

    char text[sizeof("4294967295\n")];
    size_t n = fread(text, 1, sizeof(text), file);
    int error = ferror(file) ? -errno : 0;
    fclose(file);
    if (error) return error;
    if (!n || n == sizeof(text)) return -EIO;
    if (text[n - 1] == '\n') --n;
    text[n] = '\0';
    if (!n || strspn(text, "0123456789") != n) return -EIO;

    unsigned long long pages = strtoull(text, NULL, 10);
    if (pages > UINT32_MAX || pages > (SIZE_MAX - *total) / MALI_PAGE_BYTES) {
        return -EOVERFLOW;
    }
    *total += (size_t)pages * MALI_PAGE_BYTES;
    return 0;
}

static int init(const memtrack_module_t *module) {
    (void)module;
    return 0;
}

static int get_memory(const memtrack_module_t *module, pid_t pid, int type,
                      struct memtrack_record *records, size_t *num_records) {
    (void)module;
    if (!num_records) return -EINVAL;
    if (type != MEMTRACK_TYPE_GL) {
        *num_records = 0;
        return -ENODEV;
    }
    size_t capacity = *num_records;
    *num_records = 1;
    if (pid < 0) return -EINVAL;
    if (!capacity) return 0;
    if (!records) return -EINVAL;
    records[0] = (struct memtrack_record){
        .flags = MEMTRACK_FLAG_SMAPS_UNACCOUNTED | MEMTRACK_FLAG_PRIVATE |
                 MEMTRACK_FLAG_NONSECURE,
    };

    DIR *dir = opendir(MALI_CONTEXTS);
    if (!dir) return -errno;
    char prefix[sizeof("2147483647_")];
    size_t len = snprintf(prefix, sizeof(prefix), "%d_", pid);
    size_t total = 0;
    int error;
    for (;;) {
        errno = 0;
        struct dirent *entry = readdir(dir);
        if (!entry) {
            error = -errno;
            break;
        }
        if (strncmp(entry->d_name, prefix, len)) continue;
        const char *id = entry->d_name + len;
        if (!*id || id[strspn(id, "0123456789")]) continue;
        error = add_context(entry->d_name, &total);
        if (error) break;
    }
    closedir(dir);
    if (!error) records[0].size_in_bytes = total;
    return error;
}

memtrack_module_t HAL_MODULE_INFO_SYM = {
    .common = {
        .tag = HARDWARE_MODULE_TAG,
        .module_api_version = MEMTRACK_MODULE_API_VERSION_0_1,
        .hal_api_version = HARDWARE_HAL_API_VERSION,
        .id = MEMTRACK_HARDWARE_MODULE_ID,
        .name = "MStar M7332 Mali Memtrack",
        .author = "LineageOS",
    },
    .init = init,
    .getMemory = get_memory,
};
