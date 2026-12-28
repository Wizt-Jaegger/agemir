#define _POSIX_C_SOURCE 200809L
#include "../agemir_api.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern const char *agemir_resource_path(const char *relative_path);
extern void agemir_credentials_path_buf(char *out, size_t size);

typedef int (*AgemirTestTransportFn)(
    const char *method,
    const char *url,
    const char *const *headers,
    size_t header_count,
    const char *body,
    long timeout_seconds,
    long *out_http_status,
    char **out_body,
    char *out_error,
    size_t error_size,
    void *ctx);
extern void provider_set_transport_hook(AgemirTestTransportFn fn, void *ctx);

static void check_cond(int cond, const char *expr, int line) {
    if (!cond) {
        fprintf(stderr, "CHECK FAILED at line %d: %s\n", line, expr);
        abort();
    }
}
#define CHECK(expr) check_cond((expr) != 0, #expr, __LINE__)

static void write_state(const char *directory) {
    char path[256];
    snprintf(path, sizeof(path), "%s/progress_state.txt", directory);
    FILE *file = fopen(path, "w");
    assert(file);
    fputs("status:running\n", file);
    fputs("task:Create native window\n", file);
    fputs("reason:Waiting for model\n", file);
    fputs("attempts:3\n", file);
    fputs("updated:2026-11-26\n", file);
    fclose(file);
}

static void restore_env(const char *name, const char *saved) {
    if (saved) {
        assert(setenv(name, saved, 1) == 0);
    } else {
        assert(unsetenv(name) == 0);
    }
}

static void test_resource_path_no_aliasing(void) {
    char joined[1200];
    int written = snprintf(joined, sizeof(joined), "%s|%s",
                           agemir_resource_path("a.txt"),
                           agemir_resource_path("b.txt"));
    assert(written > 0 && (size_t)written < sizeof(joined));
    char *sep = strchr(joined, '|');
    assert(sep);
    *sep = '\0';
    const char *first = joined;
    const char *second = sep + 1;
    assert(strcmp(first, second) != 0);
    assert(strstr(first, "a.txt") != NULL);
    assert(strstr(second, "b.txt") != NULL);

    const char *orig_cfg = getenv("AGEMIR_CONFIG_FILE");
    char *saved_cfg = orig_cfg ? strdup(orig_cfg) : NULL;
    const char *orig_creds = getenv("AGEMIR_CREDENTIALS_FILE");
    char *saved_creds = orig_creds ? strdup(orig_creds) : NULL;
    assert(!orig_cfg || saved_cfg);
    assert(!orig_creds || saved_creds);

    char creds[512];
    assert(unsetenv("AGEMIR_CREDENTIALS_FILE") == 0);
    assert(setenv("AGEMIR_CONFIG_FILE", "/tmp/x/config.txt", 1) == 0);
    agemir_credentials_path_buf(creds, sizeof(creds));
    assert(strcmp(creds, "/tmp/x/credentials.txt") == 0);

    assert(setenv("AGEMIR_CONFIG_FILE", "config.txt", 1) == 0);
    agemir_credentials_path_buf(creds, sizeof(creds));
    assert(strcmp(creds, "credentials.txt") == 0);

    assert(setenv("AGEMIR_CREDENTIALS_FILE", "/tmp/y/creds.txt", 1) == 0);
    agemir_credentials_path_buf(creds, sizeof(creds));
    assert(strcmp(creds, "/tmp/y/creds.txt") == 0);

    restore_env("AGEMIR_CONFIG_FILE", saved_cfg);
    restore_env("AGEMIR_CREDENTIALS_FILE", saved_creds);
    free(saved_cfg);
    free(saved_creds);
}

static char *dup_env(const char *name) {
    const char *val = getenv(name);
    if (!val) return NULL;
    char *copy = strdup(val);
    CHECK(copy != NULL);
    return copy;
}

typedef struct MockProbeState {
    int calls;
    int fail_with_secret;
    int saw_auth_header;
    char url[512];
    char body[2048];
} MockProbeState;

static int mock_probe_transport(const char *method,
                                const char *url,
                                const char *const *headers,
                                size_t header_count,
                                const char *body,
                                long timeout_seconds,
                                long *out_http_status,
                                char **out_body,
                                char *out_error,
                                size_t error_size,
                                void *ctx) {
    (void)method;
    (void)timeout_seconds;
    MockProbeState *state = (MockProbeState *)ctx;
    state->calls++;
    snprintf(state->url, sizeof(state->url), "%s", url ? url : "");
    snprintf(state->body, sizeof(state->body), "%s", body ? body : "");
    for (size_t i = 0; i < header_count; i++) {
        if (headers && headers[i] &&
            strstr(headers[i], "Authorization: Bearer sk-test-secret-1234") != NULL) {
            state->saw_auth_header = 1;
        }
    }
    if (state->fail_with_secret) {
        *out_http_status = 401;
        *out_body = strdup("{\"error\":\"invalid key sk-test-secret-1234\"}");
        if (out_error && error_size > 0) out_error[0] = '\0';
        return 0;
    }
    *out_http_status = 200;
    *out_body = strdup("{\"choices\":[{\"message\":{\"content\":\"OK\"}}]}");
    CHECK(*out_body != NULL);
    if (out_error && error_size > 0) out_error[0] = '\0';
    return 0;
}

static void test_api_provider_settings_isolation(AgemirRuntime *rt) {
    char *saved_cfg = dup_env("AGEMIR_CONFIG_FILE");
    char *saved_creds = dup_env("AGEMIR_CREDENTIALS_FILE");
    char *saved_gemini = dup_env("GEMINI_API_KEY");
    char *saved_openai = dup_env("OPENAI_API_KEY");
    char *saved_anthropic = dup_env("ANTHROPIC_API_KEY");
    char *saved_generic = dup_env("AGEMIR_API_KEY");

    const char *cfg_path = "api-smoke-resources/provider-test-config.txt";
    const char *creds_path = "api-smoke-resources/provider-test-creds.txt";
    remove(cfg_path);
    remove(creds_path);

    CHECK(setenv("AGEMIR_CONFIG_FILE", cfg_path, 1) == 0);
    CHECK(setenv("AGEMIR_CREDENTIALS_FILE", creds_path, 1) == 0);
    CHECK(unsetenv("GEMINI_API_KEY") == 0);
    CHECK(unsetenv("OPENAI_API_KEY") == 0);
    CHECK(unsetenv("ANTHROPIC_API_KEY") == 0);
    CHECK(unsetenv("AGEMIR_API_KEY") == 0);

    char buf[256];
    /* Default provider is ollama. */
    CHECK(agemir_runtime_get_setting(rt, "provider", buf, sizeof(buf)));
    CHECK(strcmp(buf, "ollama") == 0);
    CHECK(agemir_runtime_get_setting(rt, "api_base_url", buf, sizeof(buf)));
    CHECK(buf[0] == '\0');
    CHECK(agemir_runtime_get_setting(rt, "api_model", buf, sizeof(buf)));
    CHECK(buf[0] == '\0');
    CHECK(agemir_runtime_get_setting(rt, "api_key_set", buf, sizeof(buf)));
    CHECK(strcmp(buf, "0") == 0);
    strcpy(buf, "sentinel");
    CHECK(!agemir_runtime_get_setting(rt, "api_key", buf, sizeof(buf)));
    CHECK(buf[0] == '\0');

    /* Online-only settings rejected on ollama; api_key_set is read-only. */
    CHECK(!agemir_runtime_set_setting(rt, "api_base_url", "https://example.com"));
    CHECK(!agemir_runtime_set_setting(rt, "api_model", "gpt-4o-mini"));
    CHECK(!agemir_runtime_set_setting(rt, "api_key", "sk-test"));
    CHECK(!agemir_runtime_set_setting(rt, "api_key_set", "1"));
    CHECK(!agemir_runtime_set_setting(rt, "provider", "unknown-provider"));

    /* Switch to openai and verify validation rejections. */
    CHECK(agemir_runtime_set_setting(rt, "provider", "openai"));
    CHECK(agemir_runtime_get_setting(rt, "provider", buf, sizeof(buf)));
    CHECK(strcmp(buf, "openai") == 0);

    CHECK(!agemir_runtime_set_setting(rt, "api_base_url", "ftp://bad.example"));
    CHECK(!agemir_runtime_set_setting(rt, "api_base_url", "https://bad url.example"));
    CHECK(!agemir_runtime_set_setting(rt, "api_base_url", "https://bad\nurl.example"));
    char too_long_url[260];
    strcpy(too_long_url, "https://");
    memset(too_long_url + 8, 'a', sizeof(too_long_url) - 9);
    too_long_url[sizeof(too_long_url) - 1] = '\0';
    CHECK(!agemir_runtime_set_setting(rt, "api_base_url", too_long_url));

    CHECK(!agemir_runtime_set_setting(rt, "api_model", "bad\nmodel"));
    CHECK(!agemir_runtime_set_setting(rt, "api_model", "bad\rmodel"));
    char too_long_model[129];
    memset(too_long_model, 'm', 128);
    too_long_model[128] = '\0';
    CHECK(!agemir_runtime_set_setting(rt, "api_model", too_long_model));

    CHECK(!agemir_runtime_set_setting(rt, "api_key", "bad\nkey"));

    /* Configure openai custom URL, model, and write-only key. */
    CHECK(agemir_runtime_set_setting(rt, "api_base_url", "https://custom.openai.example/v1"));
    CHECK(agemir_runtime_set_setting(rt, "api_model", "custom-coder-xl"));
    CHECK(agemir_runtime_set_setting(rt, "api_key", "sk-test-secret-1234"));

    CHECK(agemir_runtime_get_setting(rt, "api_key_set", buf, sizeof(buf)));
    CHECK(strcmp(buf, "1") == 0);
    strcpy(buf, "must-be-cleared");
    CHECK(!agemir_runtime_get_setting(rt, "api_key", buf, sizeof(buf)));
    CHECK(buf[0] == '\0');
    CHECK(agemir_runtime_get_setting(rt, "api_base_url", buf, sizeof(buf)));
    CHECK(strcmp(buf, "https://custom.openai.example/v1") == 0);
    CHECK(agemir_runtime_get_setting(rt, "api_model", buf, sizeof(buf)));
    CHECK(strcmp(buf, "custom-coder-xl") == 0);

    /* Switch to gemini: verify full isolation. */
    CHECK(agemir_runtime_set_setting(rt, "provider", "gemini"));
    CHECK(agemir_runtime_get_setting(rt, "provider", buf, sizeof(buf)));
    CHECK(strcmp(buf, "gemini") == 0);
    CHECK(agemir_runtime_get_setting(rt, "api_base_url", buf, sizeof(buf)));
    CHECK(buf[0] == '\0');
    CHECK(agemir_runtime_get_setting(rt, "api_model", buf, sizeof(buf)));
    CHECK(buf[0] == '\0');
    CHECK(agemir_runtime_get_setting(rt, "api_key_set", buf, sizeof(buf)));
    CHECK(strcmp(buf, "0") == 0);

    /* Switch back to openai: verify preserved settings. */
    CHECK(agemir_runtime_set_setting(rt, "provider", "openai"));
    CHECK(agemir_runtime_get_setting(rt, "api_base_url", buf, sizeof(buf)));
    CHECK(strcmp(buf, "https://custom.openai.example/v1") == 0);
    CHECK(agemir_runtime_get_setting(rt, "api_model", buf, sizeof(buf)));
    CHECK(strcmp(buf, "custom-coder-xl") == 0);
    CHECK(agemir_runtime_get_setting(rt, "api_key_set", buf, sizeof(buf)));
    CHECK(strcmp(buf, "1") == 0);

    /* Connectivity probe succeeds with mock transport hook and redacts key on error. */
    MockProbeState mock = {0};
    provider_set_transport_hook(mock_probe_transport, &mock);
    char probe_err[256] = "dirty";
    CHECK(agemir_runtime_test_provider(rt, probe_err, sizeof(probe_err)));
    CHECK(mock.calls == 1);
    CHECK(mock.saw_auth_header == 1);
    CHECK(strcmp(mock.url, "https://custom.openai.example/v1/chat/completions") == 0);
    CHECK(strstr(mock.body, "custom-coder-xl") != NULL);

    mock.fail_with_secret = 1;
    CHECK(!agemir_runtime_test_provider(rt, probe_err, sizeof(probe_err)));
    CHECK(probe_err[0] != '\0');
    CHECK(strstr(probe_err, "sk-test-secret-1234") == NULL);
    CHECK(strstr(probe_err, "[REDACTED]") != NULL);
    provider_set_transport_hook(NULL, NULL);

    /* Clearing key and base URL. */
    CHECK(agemir_runtime_set_setting(rt, "api_key", ""));
    CHECK(agemir_runtime_get_setting(rt, "api_key_set", buf, sizeof(buf)));
    CHECK(strcmp(buf, "0") == 0);
    CHECK(agemir_runtime_set_setting(rt, "api_base_url", ""));
    CHECK(agemir_runtime_get_setting(rt, "api_base_url", buf, sizeof(buf)));
    CHECK(buf[0] == '\0');

    /* Restore default provider and clean up. */
    CHECK(agemir_runtime_set_setting(rt, "provider", "ollama"));
    remove(cfg_path);
    remove(creds_path);

    restore_env("AGEMIR_CONFIG_FILE", saved_cfg);
    restore_env("AGEMIR_CREDENTIALS_FILE", saved_creds);
    restore_env("GEMINI_API_KEY", saved_gemini);
    restore_env("OPENAI_API_KEY", saved_openai);
    restore_env("ANTHROPIC_API_KEY", saved_anthropic);
    restore_env("AGEMIR_API_KEY", saved_generic);
    free(saved_cfg);
    free(saved_creds);
    free(saved_gemini);
    free(saved_openai);
    free(saved_anthropic);
    free(saved_generic);
}

int main(void) {
    assert(system("mkdir -p api-smoke-resources/languages") == 0);
    FILE *language_file = fopen("api-smoke-resources/languages/English.txt", "w");
    assert(language_file);
    fputs("API smoke language\n", language_file);
    fclose(language_file);
    assert(setenv("AGEMIR_RESOURCE_DIR", "api-smoke-resources", 1) == 0);
    test_resource_path_no_aliasing();
    AgemirRuntime *runtime = agemir_runtime_create();
    assert(runtime);

    const int ollama_was_available = agemir_runtime_ollama_available();
    const char *initial_path = getenv("PATH");
    char *saved_initial_path = strdup(initial_path ? initial_path : "");
    assert(saved_initial_path);
    assert(setenv("PATH", "/agemir-test-no-commands", 1) == 0);
    assert(!agemir_runtime_ollama_available());
    assert(setenv("PATH", saved_initial_path, 1) == 0);
    free(saved_initial_path);
    assert(agemir_runtime_ollama_available() == ollama_was_available);

    char value[64] = "unchanged";
    assert(agemir_runtime_get_setting(runtime, "model", value, sizeof(value)));
    assert(value[0]);
    assert(agemir_runtime_set_setting(runtime, "model", "auto"));
    int automatic = 0;
    char resolved_model[64] = "";
    assert(agemir_runtime_current_model(runtime, resolved_model, sizeof(resolved_model),
                                        &automatic));
    assert(automatic);
    assert(resolved_model[0]);
    assert(agemir_runtime_model_count(runtime) > 0);
    AgemirModel catalog_model;
    assert(agemir_runtime_model_at(runtime, 0, &catalog_model));
    assert(catalog_model.tag[0]);
    assert(!agemir_runtime_get_setting(runtime, "model", value, 1));
    assert(value[0] == '\0');
    assert(agemir_runtime_set_setting(runtime, "project_path", "/tmp/agemir work"));
    FILE *isolated_config = fopen("api-smoke-resources/config/config.txt", "r");
    assert(isolated_config);
    fclose(isolated_config);
    char project_path[512] = "";
    assert(agemir_runtime_get_setting(runtime, "project_path", project_path, sizeof(project_path)));
    assert(strcmp(project_path, "/tmp/agemir work") == 0);
    char short_path[8] = "short";
    assert(!agemir_runtime_get_setting(runtime, "project_path", short_path, sizeof(short_path)));
    assert(short_path[0] == '\0');
    char too_long_path[513];
    memset(too_long_path, 'x', sizeof(too_long_path) - 1);
    too_long_path[sizeof(too_long_path) - 1] = '\0';
    assert(!agemir_runtime_set_setting(runtime, "project_path", too_long_path));
    assert(!agemir_runtime_set_setting(runtime, "project_path", "bad\npath"));
    assert(!agemir_runtime_set_setting(runtime, "language", "0"));
    assert(agemir_runtime_set_setting(runtime, "language", "1"));
    assert(!agemir_runtime_set_setting(runtime, "unknown", "value"));

    char error[128] = "not cleared";
    AgemirRequest request = {0};
    assert(!agemir_runtime_execute(runtime, &request, error, sizeof(error)));
    assert(strcmp(error, "unsupported operation") == 0);
    assert(!agemir_runtime_execute(runtime, NULL, error, sizeof(error)));
    assert(strstr(error, "required"));

    assert(system("mkdir -p api-smoke-project") == 0);
    write_state("api-smoke-project");
    AgemirStatus status;
    assert(agemir_runtime_get_status(runtime, "api-smoke-project", &status));
    assert(strcmp(status.state, "running") == 0);
    assert(strcmp(status.task, "Create native window") == 0);
    assert(status.attempts == 3);
    assert(strcmp(status.phase, "running") == 0);
    assert(strcmp(status.current_task, "Create native window") == 0);
    assert(status.retry_attempt == 3);
    assert(!agemir_runtime_get_status(runtime, "api-smoke-missing", &status));

    assert(agemir_runtime_pause(runtime, "api-smoke-project", error, sizeof(error)));
    FILE *pause_file = fopen("api-smoke-project/PAUSE", "r");
    assert(pause_file);
    fclose(pause_file);
    assert(!agemir_runtime_pause(runtime, "", error, sizeof(error)));
    assert(strstr(error, "required"));

    FILE *ledger = fopen("api-smoke-project/tasks.txt", "w");
    assert(ledger);
    fclose(ledger);
    const char *current_path = getenv("PATH");
    char *saved_path = strdup(current_path ? current_path : "");
    assert(saved_path);
    assert(setenv("PATH", "/agemir-test-no-commands", 1) == 0);
    request.operation = AGEMIR_RUN_PROJECT;
    request.project_path = "api-smoke-project";
    request.model = "test-model";
    assert(!agemir_runtime_execute(runtime, &request, error, sizeof(error)));
    assert(strstr(error, "Ollama is not installed"));
    assert(setenv("PATH", saved_path, 1) == 0);
    free(saved_path);

    test_api_provider_settings_isolation(runtime);

    agemir_runtime_destroy(runtime);
    puts("api smoke: passed");
    return 0;
}
