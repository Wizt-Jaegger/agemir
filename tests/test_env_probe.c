#define _POSIX_C_SOURCE 200809L
#include "../projectLibraries/env_probe.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define CHECK(expr)                                                              \
    do {                                                                         \
        if (!(expr)) {                                                           \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__,     \
                    #expr);                                                      \
            abort();                                                             \
        }                                                                        \
    } while (0)

static void restore_path(const char *saved_path) {
    if (saved_path) {
        CHECK(setenv("PATH", saved_path, 1) == 0);
    } else {
        CHECK(unsetenv("PATH") == 0);
    }
}

static void create_file_with_mode(const char *dir, const char *name, mode_t mode) {
    char path[512];
    int written = snprintf(path, sizeof(path), "%s/%s", dir, name);
    CHECK(written > 0 && (size_t)written < sizeof(path));

    FILE *f = fopen(path, "wb");
    CHECK(f != NULL);
    fputs("#!/bin/sh\n", f);
    CHECK(fclose(f) == 0);
    CHECK(chmod(path, mode) == 0);
}

static void create_subdir(const char *dir, const char *name) {
    char path[512];
    int written = snprintf(path, sizeof(path), "%s/%s", dir, name);
    CHECK(written > 0 && (size_t)written < sizeof(path));
    CHECK(mkdir(path, 0755) == 0);
}

static void remove_entry(const char *dir, const char *name, int is_dir) {
    char path[512];
    int written = snprintf(path, sizeof(path), "%s/%s", dir, name);
    CHECK(written > 0 && (size_t)written < sizeof(path));
    if (is_dir) {
        CHECK(rmdir(path) == 0);
    } else {
        CHECK(unlink(path) == 0);
    }
}

static void test_env_probe_detects_present_and_missing(void) {
    const char *orig_path = getenv("PATH");
    char *saved_path = orig_path ? strdup(orig_path) : NULL;
    CHECK(!orig_path || saved_path);

    char tmpl[] = "/tmp/agemir-env-probe-XXXXXX";
    char *tmpdir = mkdtemp(tmpl);
    CHECK(tmpdir != NULL);

    create_file_with_mode(tmpdir, "python3", 0755);
    create_file_with_mode(tmpdir, "gcc", 0755);

    CHECK(setenv("PATH", tmpdir, 1) == 0);

    EnvProbeInfo info;
    env_probe_collect(&info);

    CHECK(info.tool_count == 16);
    CHECK(strcmp(info.os_name, OS_NAME) == 0);
    CHECK(env_probe_has_tool(&info, "python3") == 1);
    CHECK(env_probe_has_tool(&info, "gcc") == 1);
    CHECK(env_probe_has_tool(&info, "node") == 0);
    CHECK(env_probe_has_tool(&info, "nonexistent-tool") == 0);
    CHECK(env_probe_has_tool(NULL, "python3") == 0);
    CHECK(env_probe_has_tool(&info, NULL) == 0);

    char prompt[1024];
    int written = env_probe_format_prompt(&info, prompt, sizeof(prompt));
    CHECK(written > 0);
    CHECK((size_t)written == strlen(prompt));
    CHECK(strstr(prompt, OS_NAME) != NULL);

    const char *avail_section = strstr(prompt, "Available tools:");
    const char *missing_section = strstr(prompt, "Missing tools:");
    CHECK(avail_section != NULL);
    CHECK(missing_section != NULL);
    CHECK(avail_section < missing_section);

    const char *py_pos = strstr(avail_section, "python3");
    const char *gcc_pos = strstr(avail_section, "gcc");
    const char *node_pos = strstr(missing_section, "node");
    CHECK(py_pos != NULL && py_pos < missing_section);
    CHECK(gcc_pos != NULL && gcc_pos < missing_section);
    CHECK(node_pos != NULL);

    remove_entry(tmpdir, "python3", 0);
    remove_entry(tmpdir, "gcc", 0);
    CHECK(rmdir(tmpdir) == 0);
    restore_path(saved_path);
    free(saved_path);
}

static void test_env_probe_ignores_non_executable(void) {
    const char *orig_path = getenv("PATH");
    char *saved_path = orig_path ? strdup(orig_path) : NULL;
    CHECK(!orig_path || saved_path);

    char tmpl[] = "/tmp/agemir-env-probe-XXXXXX";
    char *tmpdir = mkdtemp(tmpl);
    CHECK(tmpdir != NULL);

    create_file_with_mode(tmpdir, "cargo", 0644);
    create_subdir(tmpdir, "go");

    char test_path[1024];
    int path_len = snprintf(test_path, sizeof(test_path),
                            "::/agemir-nonexistent-dir:%s", tmpdir);
    CHECK(path_len > 0 && (size_t)path_len < sizeof(test_path));
    CHECK(setenv("PATH", test_path, 1) == 0);

    EnvProbeInfo info;
    env_probe_collect(&info);

    CHECK(env_probe_has_tool(&info, "cargo") == 0);
    CHECK(env_probe_has_tool(&info, "go") == 0);

    char prompt[1024];
    int written = env_probe_format_prompt(&info, prompt, sizeof(prompt));
    CHECK(written > 0);
    CHECK(strstr(prompt, "Available tools: (none)") != NULL);

    remove_entry(tmpdir, "cargo", 0);
    remove_entry(tmpdir, "go", 1);
    CHECK(rmdir(tmpdir) == 0);
    restore_path(saved_path);
    free(saved_path);
}

static void test_env_probe_small_buffer_fails_cleanly(void) {
    const char *orig_path = getenv("PATH");
    char *saved_path = orig_path ? strdup(orig_path) : NULL;
    CHECK(!orig_path || saved_path);

    CHECK(unsetenv("PATH") == 0);
    EnvProbeInfo info;
    env_probe_collect(&info);

    char buf[4] = {'X', 'Y', 'Z', 'W'};
    int res = env_probe_format_prompt(&info, buf, sizeof(buf));
    CHECK(res < 0);
    CHECK(memchr(buf, '\0', sizeof(buf)) != NULL);

    CHECK(env_probe_format_prompt(&info, buf, 0) < 0);
    CHECK(env_probe_format_prompt(&info, NULL, 64) < 0);
    CHECK(env_probe_format_prompt(NULL, buf, sizeof(buf)) < 0);
    CHECK(buf[0] == '\0');

    restore_path(saved_path);
    free(saved_path);
}

int main(void) {
    test_env_probe_detects_present_and_missing();
    test_env_probe_ignores_non_executable();
    test_env_probe_small_buffer_fails_cleanly();
    puts("env probe: passed");
    return 0;
}
