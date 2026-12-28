#ifndef ENV_PROBE_H
#define ENV_PROBE_H

#include "utils.h"

#include <limits.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#if defined(_WIN32)
#include <io.h>
#else
#include <unistd.h>
#endif

#define ENV_PROBE_TOOL_COUNT 16

typedef struct EnvToolStatus {
    const char *name;
    int available;
} EnvToolStatus;

typedef struct EnvProbeInfo {
    char os_name[32];
    EnvToolStatus tools[ENV_PROBE_TOOL_COUNT];
    size_t tool_count;
} EnvProbeInfo;

static inline int env_probe_candidate_is_executable(const char *path) {
    if (!path || !file_exists(path)) return 0;
#if defined(_WIN32)
    DWORD attrs = GetFileAttributesA(path);
    return attrs != INVALID_FILE_ATTRIBUTES &&
           !(attrs & FILE_ATTRIBUTE_DIRECTORY) &&
           _access(path, 0) == 0;
#else
    struct stat st;
    if (stat(path, &st) != 0 || !S_ISREG(st.st_mode)) return 0;
    return access(path, X_OK) == 0;
#endif
}

static inline int env_probe_join_candidate(char *out, size_t out_size,
                                           const char *dir, size_t dir_len,
                                           const char *tool, size_t tool_len,
                                           const char *ext, size_t ext_len) {
    if (!out || out_size == 0 || dir_len == 0 || tool_len == 0) return 0;
#if defined(_WIN32)
    const char sep = '\\';
    int needs_sep = (dir[dir_len - 1] != '\\' && dir[dir_len - 1] != '/');
#else
    const char sep = '/';
    int needs_sep = (dir[dir_len - 1] != '/');
#endif
    size_t sep_len = needs_sep ? 1u : 0u;
    if (dir_len >= out_size || sep_len >= out_size - dir_len ||
        tool_len >= out_size - dir_len - sep_len ||
        ext_len >= out_size - dir_len - sep_len - tool_len) {
        return 0;
    }

    size_t pos = 0;
    memcpy(out + pos, dir, dir_len);
    pos += dir_len;
    if (needs_sep) {
        out[pos++] = sep;
    }
    memcpy(out + pos, tool, tool_len);
    pos += tool_len;
    if (ext && ext_len > 0) {
        memcpy(out + pos, ext, ext_len);
        pos += ext_len;
    }
    out[pos] = '\0';
    return 1;
}

static inline int env_probe_dir_has_tool(const char *dir, size_t dir_len,
                                         const char *tool) {
    if (!dir || dir_len == 0 || !tool || !tool[0]) return 0;
    size_t tool_len = strlen(tool);
    char candidate[4096];

#if defined(_WIN32)
    const char *pathext = getenv("PATHEXT");
    if (!pathext || !pathext[0]) {
        pathext = ".COM;.EXE;.BAT;.CMD";
    }
    const char *p = pathext;
    while (*p) {
        size_t ext_len = strcspn(p, ";");
        if (ext_len > 0 &&
            env_probe_join_candidate(candidate, sizeof(candidate),
                                     dir, dir_len, tool, tool_len,
                                     p, ext_len) &&
            env_probe_candidate_is_executable(candidate)) {
            return 1;
        }
        p += ext_len;
        if (*p == ';') p++;
    }
    return 0;
#else
    if (!env_probe_join_candidate(candidate, sizeof(candidate),
                                  dir, dir_len, tool, tool_len,
                                  NULL, 0)) {
        return 0;
    }
    return env_probe_candidate_is_executable(candidate);
#endif
}

static inline int env_probe_tool_on_path(const char *path_env, const char *tool) {
    if (!path_env || !path_env[0] || !tool || !tool[0]) return 0;
#if defined(_WIN32)
    const char sep[] = ";";
#else
    const char sep[] = ":";
#endif
    const char *p = path_env;
    while (*p) {
        size_t seg_len = strcspn(p, sep);
        if (seg_len > 0 && env_probe_dir_has_tool(p, seg_len, tool)) {
            return 1;
        }
        p += seg_len;
        if (*p == sep[0]) p++;
    }
    return 0;
}

static inline int env_probe_append(char *out, size_t size, size_t *offset,
                                   const char *text) {
    if (!out || !offset || !text || *offset >= size) return -1;
    size_t len = strlen(text);
    if (len >= size - *offset) {
        out[*offset] = '\0';
        return -1;
    }
    memcpy(out + *offset, text, len);
    *offset += len;
    out[*offset] = '\0';
    return 0;
}

void env_probe_collect(EnvProbeInfo *info) {
    static const char *const PROBE_TOOLS[ENV_PROBE_TOOL_COUNT] = {
        "python3", "python", "gcc", "g++", "clang", "make", "meson", "ninja",
        "node", "npm", "cargo", "go", "git", "sh", "bash", "curl"
    };

    if (!info) return;
    memset(info, 0, sizeof(*info));
    snprintf(info->os_name, sizeof(info->os_name), "%s", OS_NAME);

    const char *path_env = getenv("PATH");
    for (size_t i = 0; i < ENV_PROBE_TOOL_COUNT; i++) {
        info->tools[i].name = PROBE_TOOLS[i];
        info->tools[i].available = env_probe_tool_on_path(path_env, PROBE_TOOLS[i]);
    }
    info->tool_count = ENV_PROBE_TOOL_COUNT;
}

int env_probe_has_tool(const EnvProbeInfo *info, const char *name) {
    if (!info || !name || !name[0]) return 0;
    size_t count = info->tool_count <= ENV_PROBE_TOOL_COUNT
                       ? info->tool_count
                       : ENV_PROBE_TOOL_COUNT;
    for (size_t i = 0; i < count; i++) {
        if (info->tools[i].name && strcmp(info->tools[i].name, name) == 0) {
            return info->tools[i].available ? 1 : 0;
        }
    }
    return 0;
}

int env_probe_format_prompt(const EnvProbeInfo *info, char *out, size_t size) {
    if (!out || size == 0) return -1;
    out[0] = '\0';
    if (!info) return -1;

    size_t count = info->tool_count <= ENV_PROBE_TOOL_COUNT
                       ? info->tool_count
                       : ENV_PROBE_TOOL_COUNT;
    const char *os_label = info->os_name[0] ? info->os_name : OS_NAME;
    size_t offset = 0;

    if (env_probe_append(out, size, &offset, "OS: ") != 0 ||
        env_probe_append(out, size, &offset, os_label) != 0 ||
        env_probe_append(out, size, &offset, "\nAvailable tools: ") != 0) {
        out[0] = '\0';
        return -1;
    }

    int avail_count = 0;
    for (size_t i = 0; i < count; i++) {
        if (!info->tools[i].name || !info->tools[i].available) continue;
        if (avail_count > 0 && env_probe_append(out, size, &offset, ", ") != 0) {
            out[0] = '\0';
            return -1;
        }
        if (env_probe_append(out, size, &offset, info->tools[i].name) != 0) {
            out[0] = '\0';
            return -1;
        }
        avail_count++;
    }
    if (avail_count == 0 && env_probe_append(out, size, &offset, "(none)") != 0) {
        out[0] = '\0';
        return -1;
    }

    if (env_probe_append(out, size, &offset, "\nMissing tools: ") != 0) {
        out[0] = '\0';
        return -1;
    }

    int missing_count = 0;
    for (size_t i = 0; i < count; i++) {
        if (!info->tools[i].name || info->tools[i].available) continue;
        if (missing_count > 0 && env_probe_append(out, size, &offset, ", ") != 0) {
            out[0] = '\0';
            return -1;
        }
        if (env_probe_append(out, size, &offset, info->tools[i].name) != 0) {
            out[0] = '\0';
            return -1;
        }
        missing_count++;
    }
    if (missing_count == 0 && env_probe_append(out, size, &offset, "(none)") != 0) {
        out[0] = '\0';
        return -1;
    }

    if (env_probe_append(out, size, &offset, "\n") != 0 || offset > (size_t)INT_MAX) {
        out[0] = '\0';
        return -1;
    }
    return (int)offset;
}

#endif
