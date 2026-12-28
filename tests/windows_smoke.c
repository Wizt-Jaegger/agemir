#if !defined(_WIN32)
#define _POSIX_C_SOURCE 200809L
#endif
#include "../agemir_api.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#include <direct.h>
#include <windows.h>
#define SMOKE_MKDIR(p) _mkdir(p)
#define SMOKE_SETENV(k, v) _putenv_s((k), (v))
#define SMOKE_UNSETENV(k) _putenv_s((k), "")
#else
#include <sys/stat.h>
#include <unistd.h>
#define SMOKE_MKDIR(p) mkdir((p), 0700)
#define SMOKE_SETENV(k, v) setenv((k), (v), 1)
#define SMOKE_UNSETENV(k) unsetenv((k))
#endif

#define CHECK(expr)                                                            \
    do {                                                                       \
        if (!(expr)) {                                                         \
            fprintf(stderr, "CHECK failed at %s:%d: %s\n", __FILE__, __LINE__, \
                    #expr);                                                    \
            return 1;                                                          \
        }                                                                      \
    } while (0)

typedef int (*SmokeTransportFn)(const char *method, const char *url,
                                const char *const *headers, size_t header_count,
                                const char *body, long timeout_seconds,
                                long *out_http_status, char **out_body,
                                char *out_error, size_t error_size, void *ctx);

extern void provider_set_transport_hook(SmokeTransportFn fn, void *ctx);

static int smoke_transport(const char *method, const char *url,
                           const char *const *headers, size_t header_count,
                           const char *body, long timeout_seconds,
                           long *out_http_status, char **out_body,
                           char *out_error, size_t error_size, void *ctx) {
    (void)method;
    (void)url;
    (void)headers;
    (void)header_count;
    (void)body;
    (void)timeout_seconds;
    (void)out_error;
    (void)error_size;
    (void)ctx;

    const char *reply =
        "{\"choices\":[{\"message\":{\"content\":\"OK\"}}]}";
    size_t len = strlen(reply);
    char *copy = (char *)malloc(len + 1u);
    if (!copy) return -1;
    memcpy(copy, reply, len + 1u);
    *out_http_status = 200;
    *out_body = copy;
    return 0;
}

int main(void) {
    char tmp_dir[512] = "";
    char config_file[600] = "";
    char creds_file[600] = "";
#if defined(_WIN32)
    char base[480] = "";
    DWORD n = GetTempPathA((DWORD)sizeof(base), base);
    CHECK(n > 0 && n < sizeof(base));
    snprintf(tmp_dir, sizeof(tmp_dir), "%sagemir-win-smoke-%lu", base,
             (unsigned long)GetCurrentProcessId());
#else
    snprintf(tmp_dir, sizeof(tmp_dir), "/tmp/agemir-win-smoke-%ld",
             (long)getpid());
#endif
    SMOKE_MKDIR(tmp_dir);
    snprintf(config_file, sizeof(config_file), "%s/config.txt", tmp_dir);
    snprintf(creds_file, sizeof(creds_file), "%s/credentials.txt", tmp_dir);
    remove(config_file);
    remove(creds_file);

    CHECK(SMOKE_SETENV("AGEMIR_CONFIG_FILE", config_file) == 0);
    CHECK(SMOKE_SETENV("AGEMIR_CREDENTIALS_FILE", creds_file) == 0);
    SMOKE_UNSETENV("OPENAI_API_KEY");
    SMOKE_UNSETENV("GEMINI_API_KEY");
    SMOKE_UNSETENV("ANTHROPIC_API_KEY");
    SMOKE_UNSETENV("AGEMIR_API_KEY");

    AgemirRuntime *rt = agemir_runtime_create();
    CHECK(rt != NULL);

    char buf[256];
    CHECK(agemir_runtime_get_setting(rt, "provider", buf, sizeof(buf)));
    CHECK(strcmp(buf, "ollama") == 0);

    CHECK(agemir_runtime_set_setting(rt, "provider", "openai"));
    CHECK(agemir_runtime_set_setting(rt, "api_base_url", "https://example.invalid/v1"));
    CHECK(agemir_runtime_set_setting(rt, "api_model", "smoke-model"));
    CHECK(agemir_runtime_set_setting(rt, "api_key", "sk-smoke-secret-value"));

    CHECK(agemir_runtime_get_setting(rt, "api_key_set", buf, sizeof(buf)));
    CHECK(strcmp(buf, "1") == 0);

    buf[0] = 'X';
    buf[1] = '\0';
    CHECK(!agemir_runtime_get_setting(rt, "api_key", buf, sizeof(buf)));
    CHECK(buf[0] == '\0');

    CHECK(agemir_runtime_set_setting(rt, "provider", "gemini"));
    CHECK(agemir_runtime_get_setting(rt, "api_base_url", buf, sizeof(buf)));
    CHECK(buf[0] == '\0');
    CHECK(agemir_runtime_get_setting(rt, "api_key_set", buf, sizeof(buf)));
    CHECK(strcmp(buf, "0") == 0);

    CHECK(agemir_runtime_set_setting(rt, "provider", "openai"));
    CHECK(agemir_runtime_get_setting(rt, "api_base_url", buf, sizeof(buf)));
    CHECK(strcmp(buf, "https://example.invalid/v1") == 0);
    CHECK(agemir_runtime_get_setting(rt, "api_model", buf, sizeof(buf)));
    CHECK(strcmp(buf, "smoke-model") == 0);

    provider_set_transport_hook(smoke_transport, NULL);
    char err[256] = "";
    int probe_ok = agemir_runtime_test_provider(rt, err, sizeof(err));
    provider_set_transport_hook(NULL, NULL);
    CHECK(probe_ok == 1);

    CHECK(agemir_runtime_set_setting(rt, "api_key", ""));
    CHECK(agemir_runtime_set_setting(rt, "provider", "ollama"));
    agemir_runtime_destroy(rt);

    remove(config_file);
    remove(creds_file);
#if defined(_WIN32)
    _rmdir(tmp_dir);
#else
    rmdir(tmp_dir);
#endif

    puts("windows smoke: passed");
    return 0;
}
