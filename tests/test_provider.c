#define _POSIX_C_SOURCE 200809L
#include "../projectLibraries/provider.h"

#include <cJSON.h>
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

typedef struct EnvBackup {
    const char *name;
    char *value;
} EnvBackup;

static EnvBackup env_save(const char *name) {
    EnvBackup b;
    b.name = name;
    const char *val = getenv(name);
    b.value = val ? strdup(val) : NULL;
    CHECK(!val || b.value != NULL);
    return b;
}

static void env_restore(EnvBackup *b) {
    if (b->value) {
        CHECK(setenv(b->name, b->value, 1) == 0);
        free(b->value);
        b->value = NULL;
    } else {
        CHECK(unsetenv(b->name) == 0);
    }
}

static const char *find_header(const char *const *headers, size_t count,
                               const char *prefix) {
    size_t plen = strlen(prefix);
    for (size_t i = 0; i < count; i++) {
        if (headers[i] && strncmp(headers[i], prefix, plen) == 0) {
            return headers[i] + plen;
        }
    }
    return NULL;
}

static char *dup_str(const char *s) {
    size_t n = strlen(s);
    char *copy = (char *)malloc(n + 1);
    CHECK(copy != NULL);
    memcpy(copy, s, n + 1);
    return copy;
}

typedef struct RecordedCall {
    char method[16];
    char url[512];
    char headers[8][512];
    size_t header_count;
    char *body;
    long timeout_seconds;
} RecordedCall;

typedef struct MockTransport {
    int call_count;
    RecordedCall calls[8];
    long statuses[8];
    const char *resp_bodies[8];
    const char *resp_errors[8];
    int return_codes[8];
} MockTransport;

static void mock_reset(MockTransport *m) {
    for (int i = 0; i < 8; i++) {
        free(m->calls[i].body);
    }
    memset(m, 0, sizeof(*m));
    for (int i = 0; i < 8; i++) {
        m->statuses[i] = 200;
        m->return_codes[i] = 0;
    }
}

static int mock_transport_fn(const char *method, const char *url,
                             const char *const *headers, size_t header_count,
                             const char *body, long timeout_seconds,
                             long *out_http_status, char **out_body,
                             char *out_error, size_t error_size, void *ctx) {
    MockTransport *m = (MockTransport *)ctx;
    int idx = m->call_count;
    CHECK(idx < 8);
    m->call_count++;

    RecordedCall *c = &m->calls[idx];
    snprintf(c->method, sizeof(c->method), "%s", method ? method : "");
    snprintf(c->url, sizeof(c->url), "%s", url ? url : "");
    c->header_count = header_count < 8 ? header_count : 8;
    for (size_t i = 0; i < c->header_count; i++) {
        snprintf(c->headers[i], sizeof(c->headers[i]), "%s",
                 headers[i] ? headers[i] : "");
    }
    c->body = body ? dup_str(body) : NULL;
    c->timeout_seconds = timeout_seconds;

    if (out_http_status) *out_http_status = m->statuses[idx];
    if (out_body && m->resp_bodies[idx]) {
        *out_body = dup_str(m->resp_bodies[idx]);
    } else if (out_body) {
        *out_body = NULL;
    }
    if (out_error && error_size > 0) {
        if (m->resp_errors[idx]) {
            snprintf(out_error, error_size, "%s", m->resp_errors[idx]);
        } else {
            out_error[0] = '\0';
        }
    }
    return m->return_codes[idx];
}

static void test_helpers_and_defaults(void) {
    CHECK(strcmp(provider_kind_name(PROVIDER_OLLAMA), "ollama") == 0);
    CHECK(strcmp(provider_kind_name(PROVIDER_GEMINI), "gemini") == 0);
    CHECK(strcmp(provider_kind_name(PROVIDER_OPENAI), "openai") == 0);
    CHECK(strcmp(provider_kind_name(PROVIDER_ANTHROPIC), "anthropic") == 0);

    ProviderKind kind = PROVIDER_OLLAMA;
    CHECK(provider_kind_from_name("GEMINI", &kind) == 1);
    CHECK(kind == PROVIDER_GEMINI);
    CHECK(provider_kind_from_name("openai", &kind) == 1);
    CHECK(kind == PROVIDER_OPENAI);
    CHECK(provider_kind_from_name("Anthropic", &kind) == 1);
    CHECK(kind == PROVIDER_ANTHROPIC);
    CHECK(provider_kind_from_name("ollama", &kind) == 1);
    CHECK(kind == PROVIDER_OLLAMA);
    CHECK(provider_kind_from_name("unknown", &kind) == 0);
    CHECK(provider_kind_from_name(NULL, &kind) == 0);

    CHECK(strcmp(provider_default_model(PROVIDER_GEMINI), "gemini-4-hydrogen") == 0);
    CHECK(strcmp(provider_default_model(PROVIDER_OPENAI), "gpt-4o-mini") == 0);
    CHECK(strcmp(provider_default_model(PROVIDER_ANTHROPIC), "claude-sonnet-4-5") == 0);

    CHECK(strcmp(provider_default_base_url(PROVIDER_OLLAMA), "http://127.0.0.1:11434") == 0);
    CHECK(strcmp(provider_default_base_url(PROVIDER_GEMINI), "https://generativelanguage.googleapis.com") == 0);
    CHECK(strcmp(provider_default_base_url(PROVIDER_OPENAI), "https://api.openai.com/v1") == 0);
    CHECK(strcmp(provider_default_base_url(PROVIDER_ANTHROPIC), "https://api.anthropic.com") == 0);

    CHECK(provider_has_transport_hook() == 0);
}

static void test_ollama_request_and_response(void) {
    EnvBackup saved_host = env_save("OLLAMA_HOST");
    CHECK(setenv("OLLAMA_HOST", "127.0.0.1:11435/", 1) == 0);

    MockTransport mock;
    memset(&mock, 0, sizeof(mock));
    mock_reset(&mock);
    mock.resp_bodies[0] =
        "{\"message\":{\"role\":\"assistant\",\"content\":\"{\\\"ok\\\":true}\"},"
        "\"prompt_eval_count\":42,\"eval_count\":17,\"eval_duration\":123456789}";
    mock.resp_bodies[1] = "{\"done\":true}";

    provider_set_transport_hook(mock_transport_fn, &mock);
    CHECK(provider_has_transport_hook() == 1);

    ProviderConfig cfg;
    provider_config_init(&cfg, PROVIDER_OLLAMA);
    snprintf(cfg.model, sizeof(cfg.model), "qwen2.5-coder:7b");
    cfg.num_ctx = 4096;
    cfg.keep_alive_seconds = 300;
    cfg.timeout_seconds = 90;

    ProviderRequest req;
    memset(&req, 0, sizeof(req));
    req.system_prompt = "You are a coder.";
    req.user_prompt = "Return ok.";
    req.json_schema = "{\"type\":\"object\",\"properties\":{\"ok\":{\"type\":\"boolean\"}}}";
    req.schema_name = "ok_schema";
    req.stage_label = "test";

    ProviderResponse resp;
    int ok = provider_complete(&cfg, &req, &resp);
    CHECK(ok == 1);
    CHECK(resp.ok == 1);
    CHECK(resp.http_status == 200);
    CHECK(resp.text != NULL && strcmp(resp.text, "{\"ok\":true}") == 0);
    CHECK(resp.prompt_tokens == 42);
    CHECK(resp.output_tokens == 17);
    CHECK(resp.eval_duration_ns == 123456789LL);
    provider_response_free(&resp);

    CHECK(mock.call_count == 1);
    CHECK(strcmp(mock.calls[0].method, "POST") == 0);
    CHECK(strcmp(mock.calls[0].url, "http://127.0.0.1:11435/api/chat") == 0);
    CHECK(mock.calls[0].timeout_seconds == 90);

    cJSON *body = cJSON_Parse(mock.calls[0].body);
    CHECK(body != NULL);
    CHECK(strcmp(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(body, "model")),
                 "qwen2.5-coder:7b") == 0);
    CHECK(cJSON_IsFalse(cJSON_GetObjectItemCaseSensitive(body, "stream")));
    CHECK(cJSON_IsFalse(cJSON_GetObjectItemCaseSensitive(body, "think")));
    cJSON *keep_alive = cJSON_GetObjectItemCaseSensitive(body, "keep_alive");
    CHECK(cJSON_IsString(keep_alive) && strcmp(keep_alive->valuestring, "5m") == 0);
    cJSON *opts = cJSON_GetObjectItemCaseSensitive(body, "options");
    CHECK(cJSON_IsObject(opts));
    CHECK(cJSON_GetObjectItemCaseSensitive(opts, "num_ctx")->valueint == 4096);
    CHECK(cJSON_IsNumber(cJSON_GetObjectItemCaseSensitive(opts, "temperature")));
    cJSON *fmt = cJSON_GetObjectItemCaseSensitive(body, "format");
    CHECK(cJSON_IsObject(fmt));
    CHECK(strcmp(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(fmt, "type")), "object") == 0);
    cJSON *msgs = cJSON_GetObjectItemCaseSensitive(body, "messages");
    CHECK(cJSON_IsArray(msgs) && cJSON_GetArraySize(msgs) == 2);
    cJSON_Delete(body);

    CHECK(provider_unload_model(&cfg) == 1);
    CHECK(mock.call_count == 2);
    CHECK(strcmp(mock.calls[1].url, "http://127.0.0.1:11435/api/chat") == 0);
    cJSON *ubody = cJSON_Parse(mock.calls[1].body);
    CHECK(ubody != NULL);
    cJSON *uka = cJSON_GetObjectItemCaseSensitive(ubody, "keep_alive");
    CHECK(cJSON_IsNumber(uka) && uka->valueint == 0);
    cJSON_Delete(ubody);

    provider_set_transport_hook(NULL, NULL);
    mock_reset(&mock);
    env_restore(&saved_host);
}

static void test_gemini_interactions_contract(void) {
    MockTransport mock;
    memset(&mock, 0, sizeof(mock));
    mock_reset(&mock);
    mock.resp_bodies[0] =
        "{\"steps\":["
        "{\"type\":\"thought\",\"content\":[{\"type\":\"text\",\"text\":\"ignore me\"}]},"
        "{\"type\":\"model_output\",\"content\":["
        "{\"type\":\"text\",\"text\":\"hello \"},"
        "{\"type\":\"other\",\"text\":\"skip\"},"
        "{\"type\":\"text\",\"text\":\"world\"}"
        "]}]}";

    provider_set_transport_hook(mock_transport_fn, &mock);

    ProviderConfig cfg;
    provider_config_init(&cfg, PROVIDER_GEMINI);
    snprintf(cfg.api_key, sizeof(cfg.api_key), "gem-test-key-12345");
    cfg.max_output_tokens = 1024;

    ProviderRequest req;
    memset(&req, 0, sizeof(req));
    req.system_prompt = "Sys prompt";
    req.user_prompt = "User input";
    req.json_schema = "{\"type\":\"object\",\"properties\":{\"a\":{\"type\":\"string\"}}}";
    req.max_output_tokens_override = 2048;

    ProviderResponse resp;
    int ok = provider_complete(&cfg, &req, &resp);
    CHECK(ok == 1);
    CHECK(resp.ok == 1);
    CHECK(resp.text != NULL && strcmp(resp.text, "hello world") == 0);
    provider_response_free(&resp);

    CHECK(mock.call_count == 1);
    CHECK(strcmp(mock.calls[0].url,
                 "https://generativelanguage.googleapis.com/v1beta/interactions") == 0);

    const char *hdr_ptrs[8] = {0};
    for (size_t i = 0; i < mock.calls[0].header_count; i++) hdr_ptrs[i] = mock.calls[0].headers[i];
    const char *api_key_hdr = find_header(hdr_ptrs, mock.calls[0].header_count, "x-goog-api-key: ");
    const char *rev_hdr = find_header(hdr_ptrs, mock.calls[0].header_count, "Api-Revision: ");
    CHECK(api_key_hdr && strcmp(api_key_hdr, "gem-test-key-12345") == 0);
    CHECK(rev_hdr && strcmp(rev_hdr, "2026-05-20") == 0);

    cJSON *body = cJSON_Parse(mock.calls[0].body);
    CHECK(body != NULL);
    CHECK(strcmp(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(body, "model")),
                 "gemini-4-hydrogen") == 0);
    CHECK(strcmp(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(body, "system_instruction")),
                 "Sys prompt") == 0);
    CHECK(strcmp(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(body, "input")),
                 "User input") == 0);
    cJSON *gcfg = cJSON_GetObjectItemCaseSensitive(body, "generation_config");
    CHECK(cJSON_IsObject(gcfg));
    CHECK(cJSON_GetObjectItemCaseSensitive(gcfg, "max_output_tokens")->valueint == 2048);
    CHECK(cJSON_GetObjectItemCaseSensitive(body, "temperature") == NULL);
    CHECK(cJSON_GetObjectItemCaseSensitive(body, "top_p") == NULL);
    CHECK(cJSON_GetObjectItemCaseSensitive(body, "top_k") == NULL);
    CHECK(cJSON_GetObjectItemCaseSensitive(gcfg, "temperature") == NULL);
    CHECK(cJSON_GetObjectItemCaseSensitive(gcfg, "top_p") == NULL);
    CHECK(cJSON_GetObjectItemCaseSensitive(gcfg, "top_k") == NULL);

    cJSON *rf = cJSON_GetObjectItemCaseSensitive(body, "response_format");
    CHECK(cJSON_IsObject(rf));
    CHECK(strcmp(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(rf, "type")), "text") == 0);
    CHECK(strcmp(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(rf, "mime_type")),
                 "application/json") == 0);
    CHECK(cJSON_IsObject(cJSON_GetObjectItemCaseSensitive(rf, "schema")));
    cJSON_Delete(body);

    CHECK(provider_unload_model(&cfg) == 1);
    CHECK(mock.call_count == 1); /* no-op for online provider */

    provider_set_transport_hook(NULL, NULL);
    mock_reset(&mock);
}

static void test_openai_contract_and_json_object_fallback(void) {
    EnvBackup saved_oai = env_save("OPENAI_API_KEY");
    EnvBackup saved_ag = env_save("AGEMIR_API_KEY");
    EnvBackup saved_cred = env_save("AGEMIR_CREDENTIALS_FILE");
    CHECK(unsetenv("OPENAI_API_KEY") == 0);
    CHECK(unsetenv("AGEMIR_API_KEY") == 0);
    CHECK(setenv("AGEMIR_CREDENTIALS_FILE", "/nonexistent/agemir_creds_test.txt", 1) == 0);

    MockTransport mock;
    memset(&mock, 0, sizeof(mock));
    mock_reset(&mock);
    mock.statuses[0] = 400;
    mock.resp_bodies[0] = "{\"error\":{\"message\":\"json_schema is not supported by this model\"}}";
    mock.statuses[1] = 200;
    mock.resp_bodies[1] = "{\"choices\":[{\"message\":{\"content\":\"{\\\"v\\\":1}\"}}]}";

    provider_set_transport_hook(mock_transport_fn, &mock);

    ProviderConfig cfg;
    provider_config_init(&cfg, PROVIDER_OPENAI);
    /* Empty API key against default OpenAI URL must fail cleanly */
    ProviderRequest req;
    memset(&req, 0, sizeof(req));
    req.user_prompt = "Hi";
    ProviderResponse resp;
    CHECK(provider_complete(&cfg, &req, &resp) == 0);
    CHECK(resp.ok == 0);
    CHECK(mock.call_count == 0);
    provider_response_free(&resp);

    /* With API key + json_schema, verifies strict schema and single json_object fallback */
    snprintf(cfg.api_key, sizeof(cfg.api_key), "sk-test-openai-99999");
    req.system_prompt = "Sys";
    req.user_prompt = "User";
    req.json_schema = "{\"type\":\"object\",\"properties\":{\"v\":{\"type\":\"integer\"}}}";
    req.schema_name = "my_schema";

    int ok = provider_complete(&cfg, &req, &resp);
    CHECK(ok == 1);
    CHECK(resp.ok == 1);
    CHECK(resp.used_fallback == 1);
    CHECK(resp.text != NULL && strcmp(resp.text, "{\"v\":1}") == 0);
    provider_response_free(&resp);

    CHECK(mock.call_count == 2);
    CHECK(strcmp(mock.calls[0].url, "https://api.openai.com/v1/chat/completions") == 0);
    const char *hdr_ptrs[8] = {0};
    for (size_t i = 0; i < mock.calls[0].header_count; i++) hdr_ptrs[i] = mock.calls[0].headers[i];
    const char *auth = find_header(hdr_ptrs, mock.calls[0].header_count, "Authorization: ");
    CHECK(auth && strcmp(auth, "Bearer sk-test-openai-99999") == 0);

    cJSON *b0 = cJSON_Parse(mock.calls[0].body);
    CHECK(b0 != NULL);
    cJSON *rf0 = cJSON_GetObjectItemCaseSensitive(b0, "response_format");
    CHECK(strcmp(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(rf0, "type")),
                 "json_schema") == 0);
    cJSON *js0 = cJSON_GetObjectItemCaseSensitive(rf0, "json_schema");
    CHECK(cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(js0, "strict")));
    CHECK(strcmp(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(js0, "name")),
                 "my_schema") == 0);
    cJSON_Delete(b0);

    cJSON *b1 = cJSON_Parse(mock.calls[1].body);
    CHECK(b1 != NULL);
    cJSON *rf1 = cJSON_GetObjectItemCaseSensitive(b1, "response_format");
    CHECK(strcmp(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(rf1, "type")),
                 "json_object") == 0);
    cJSON_Delete(b1);

    /* Empty key allowed when custom base_url is set (no Authorization header sent) */
    mock_reset(&mock);
    mock.resp_bodies[0] = "{\"choices\":[{\"message\":{\"content\":\"local ok\"}}]}";
    provider_config_init(&cfg, PROVIDER_OPENAI);
    snprintf(cfg.base_url, sizeof(cfg.base_url), "http://127.0.0.1:8000/v1/");
    req.json_schema = NULL;
    ok = provider_complete(&cfg, &req, &resp);
    CHECK(ok == 1);
    CHECK(resp.ok == 1);
    CHECK(resp.text != NULL && strcmp(resp.text, "local ok") == 0);
    CHECK(strcmp(mock.calls[0].url, "http://127.0.0.1:8000/v1/chat/completions") == 0);
    for (size_t i = 0; i < mock.calls[0].header_count; i++) hdr_ptrs[i] = mock.calls[0].headers[i];
    CHECK(find_header(hdr_ptrs, mock.calls[0].header_count, "Authorization: ") == NULL);
    provider_response_free(&resp);

    provider_set_transport_hook(NULL, NULL);
    mock_reset(&mock);
    env_restore(&saved_cred);
    env_restore(&saved_ag);
    env_restore(&saved_oai);
}

static void test_anthropic_messages_contract(void) {
    MockTransport mock;
    memset(&mock, 0, sizeof(mock));
    mock_reset(&mock);
    mock.resp_bodies[0] =
        "{\"content\":["
        "{\"type\":\"thinking\",\"thinking\":\"...\"},"
        "{\"type\":\"text\",\"text\":\"part1-\"},"
        "{\"type\":\"text\",\"text\":\"part2\"}"
        "]}";

    provider_set_transport_hook(mock_transport_fn, &mock);

    ProviderConfig cfg;
    provider_config_init(&cfg, PROVIDER_ANTHROPIC);
    snprintf(cfg.api_key, sizeof(cfg.api_key), "sk-ant-test-67890");
    cfg.max_output_tokens = 2048;

    ProviderRequest req;
    memset(&req, 0, sizeof(req));
    req.system_prompt = "Anthropic sys";
    req.user_prompt = "Anthropic user";
    req.json_schema = "{\"type\":\"object\",\"properties\":{\"x\":{\"type\":\"number\"}}}";

    ProviderResponse resp;
    int ok = provider_complete(&cfg, &req, &resp);
    CHECK(ok == 1);
    CHECK(resp.ok == 1);
    CHECK(resp.text != NULL && strcmp(resp.text, "part1-part2") == 0);
    provider_response_free(&resp);

    CHECK(mock.call_count == 1);
    CHECK(strcmp(mock.calls[0].url, "https://api.anthropic.com/v1/messages") == 0);
    const char *hdr_ptrs[8] = {0};
    for (size_t i = 0; i < mock.calls[0].header_count; i++) hdr_ptrs[i] = mock.calls[0].headers[i];
    const char *xkey = find_header(hdr_ptrs, mock.calls[0].header_count, "x-api-key: ");
    const char *ver = find_header(hdr_ptrs, mock.calls[0].header_count, "anthropic-version: ");
    CHECK(xkey && strcmp(xkey, "sk-ant-test-67890") == 0);
    CHECK(ver && strcmp(ver, "2023-06-01") == 0);

    cJSON *body = cJSON_Parse(mock.calls[0].body);
    CHECK(body != NULL);
    CHECK(strcmp(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(body, "model")),
                 "claude-sonnet-4-5") == 0);
    CHECK(cJSON_GetObjectItemCaseSensitive(body, "max_tokens")->valueint == 2048);
    CHECK(strcmp(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(body, "system")),
                 "Anthropic sys") == 0);
    CHECK(cJSON_GetObjectItemCaseSensitive(body, "temperature") == NULL);
    CHECK(cJSON_GetObjectItemCaseSensitive(body, "output_format") == NULL);
    cJSON *oc = cJSON_GetObjectItemCaseSensitive(body, "output_config");
    CHECK(cJSON_IsObject(oc));
    cJSON *fmt = cJSON_GetObjectItemCaseSensitive(oc, "format");
    CHECK(strcmp(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(fmt, "type")),
                 "json_schema") == 0);
    CHECK(cJSON_IsObject(cJSON_GetObjectItemCaseSensitive(fmt, "schema")));
    cJSON_Delete(body);

    provider_set_transport_hook(NULL, NULL);
    mock_reset(&mock);
}

static void test_provider_http_errors_and_redaction(void) {
    const char *secret = "sk-super-secret-value-XYZ123";
    MockTransport mock;
    memset(&mock, 0, sizeof(mock));
    mock_reset(&mock);

    /* Case 5 body: secret straddles byte 380 so pre-truncation would leak prefix */
    char straddle_body[512];
    memset(straddle_body, 'x', 370);
    snprintf(straddle_body + 370, sizeof(straddle_body) - 370, "%s tail", secret);

    /* Case 0: HTTP 200 with empty object */
    mock.resp_bodies[0] = "{}";
    /* Case 1: HTTP 200 with malformed JSON */
    mock.resp_bodies[1] = "{not-json";
    /* Case 2: HTTP 429 echoing secret inside body */
    mock.statuses[2] = 429;
    mock.resp_bodies[2] = "{\"error\":\"rate limit for sk-super-secret-value-XYZ123\"}";
    /* Case 3: HTTP 500 body echoing secret (return_code == 0) */
    mock.statuses[3] = 500;
    mock.return_codes[3] = 0;
    mock.resp_bodies[3] = "{\"error\":\"server error for sk-super-secret-value-XYZ123\"}";
    /* Case 4: transport error echoing secret */
    mock.statuses[4] = 500;
    mock.return_codes[4] = -1;
    mock.resp_errors[4] = "upstream failed with key sk-super-secret-value-XYZ123";
    /* Case 5: HTTP 500 body where secret straddles byte 380 truncation point */
    mock.statuses[5] = 500;
    mock.return_codes[5] = 0;
    mock.resp_bodies[5] = straddle_body;

    provider_set_transport_hook(mock_transport_fn, &mock);

    ProviderConfig cfg;
    provider_config_init(&cfg, PROVIDER_OPENAI);
    snprintf(cfg.api_key, sizeof(cfg.api_key), "%s", secret);

    ProviderRequest req;
    memset(&req, 0, sizeof(req));
    req.user_prompt = "hi";

    ProviderResponse resp;
    for (int i = 0; i < 6; i++) {
        int ok = provider_complete(&cfg, &req, &resp);
        CHECK(ok == 0);
        CHECK(resp.ok == 0);
        CHECK(strstr(resp.error, secret) == NULL);
        if (i >= 2) {
            CHECK(strstr(resp.error, "[REDACTED]") != NULL);
        }
        if (i == 5) {
            CHECK(strstr(resp.error, "sk-super") == NULL);
        }
        provider_response_free(&resp);
    }

    /* API keys with CR/LF must be rejected before dispatch */
    snprintf(cfg.api_key, sizeof(cfg.api_key), "sk-bad\r\nInjected: 1");
    CHECK(provider_complete(&cfg, &req, &resp) == 0);
    CHECK(resp.ok == 0);
    CHECK(mock.call_count == 6);
    CHECK(strstr(resp.error, "sk-bad") == NULL);
    provider_response_free(&resp);

    /* Two-occurrence 60-char key regression: shrinking the first occurrence
     * must not pull a truncated prefix of the second occurrence into error. */
    const char *long_secret = "sk-long-60char-secret-0123456789abcdefghijklmnopqrstuvwxyzAB";
    CHECK(strlen(long_secret) == 60);
    char two_occ_body[600];
    memset(two_occ_body, 'y', 520);
    two_occ_body[520] = '\0';
    memcpy(two_occ_body + 20, long_secret, 60);
    memcpy(two_occ_body + 390, long_secret, 60);
    char long_prefix[11];
    memcpy(long_prefix, long_secret, 10);
    long_prefix[10] = '\0';

    mock.statuses[6] = 500;
    mock.return_codes[6] = 0;
    mock.resp_bodies[6] = two_occ_body;
    snprintf(cfg.api_key, sizeof(cfg.api_key), "%s", long_secret);
    CHECK(provider_complete(&cfg, &req, &resp) == 0);
    CHECK(resp.ok == 0);
    CHECK(strstr(resp.error, "[REDACTED]") != NULL);
    CHECK(strstr(resp.error, long_secret) == NULL);
    CHECK(strstr(resp.error, long_prefix) == NULL);
    provider_response_free(&resp);

    char buf[128];
    snprintf(buf, sizeof(buf), "a=%s b=%s", secret, secret);
    provider_redact_secret(buf, secret);
    CHECK(strstr(buf, secret) == NULL);
    CHECK(strcmp(buf, "a=[REDACTED] b=[REDACTED]") == 0);

    provider_set_transport_hook(NULL, NULL);
    mock_reset(&mock);
}

static void test_credentials_store_permissions_and_precedence(void) {
    char tmpl[] = "/tmp/agemir-provider-creds-XXXXXX";
    char *tmpdir = mkdtemp(tmpl);
    CHECK(tmpdir != NULL);

    char creds_path[512];
    snprintf(creds_path, sizeof(creds_path), "%s/credentials.txt", tmpdir);

    EnvBackup saved_creds = env_save("AGEMIR_CREDENTIALS_FILE");
    EnvBackup saved_gem = env_save("GEMINI_API_KEY");
    EnvBackup saved_oai = env_save("OPENAI_API_KEY");
    EnvBackup saved_ag = env_save("AGEMIR_API_KEY");

    CHECK(setenv("AGEMIR_CREDENTIALS_FILE", creds_path, 1) == 0);
    CHECK(unsetenv("GEMINI_API_KEY") == 0);
    CHECK(unsetenv("OPENAI_API_KEY") == 0);
    CHECK(unsetenv("AGEMIR_API_KEY") == 0);

    CHECK(provider_store_api_key(PROVIDER_OLLAMA, "nope") == 0);
    CHECK(provider_store_api_key(PROVIDER_GEMINI, "bad\nkey") == 0);
    CHECK(provider_store_api_key(PROVIDER_GEMINI, "gem-stored-1111") == 1);
    CHECK(provider_store_api_key(PROVIDER_OPENAI, "oai-stored-2222") == 1);

    struct stat st;
    CHECK(stat(creds_path, &st) == 0);
    CHECK((st.st_mode & 0777) == 0600);

    char key[256];
    CHECK(provider_resolve_api_key(PROVIDER_OLLAMA, key, sizeof(key)) == 0);
    CHECK(provider_resolve_api_key(PROVIDER_GEMINI, key, sizeof(key)) == 1);
    CHECK(strcmp(key, "gem-stored-1111") == 0);

    CHECK(setenv("AGEMIR_API_KEY", "generic-env-key", 1) == 0);
    CHECK(provider_resolve_api_key(PROVIDER_GEMINI, key, sizeof(key)) == 1);
    CHECK(strcmp(key, "generic-env-key") == 0);

    CHECK(setenv("GEMINI_API_KEY", "specific-gem-env", 1) == 0);
    CHECK(provider_resolve_api_key(PROVIDER_GEMINI, key, sizeof(key)) == 1);
    CHECK(strcmp(key, "specific-gem-env") == 0);

    CHECK(unsetenv("GEMINI_API_KEY") == 0);
    CHECK(unsetenv("AGEMIR_API_KEY") == 0);
    CHECK(provider_store_api_key(PROVIDER_GEMINI, "") == 1);
    CHECK(provider_resolve_api_key(PROVIDER_GEMINI, key, sizeof(key)) == 0);
    /* Deleting Gemini key preserves OpenAI key */
    CHECK(provider_resolve_api_key(PROVIDER_OPENAI, key, sizeof(key)) == 1);
    CHECK(strcmp(key, "oai-stored-2222") == 0);

    /* Non-ENOENT read error (directory path) must fail cleanly without overwriting */
    CHECK(setenv("AGEMIR_CREDENTIALS_FILE", tmpdir, 1) == 0);
    CHECK(provider_store_api_key(PROVIDER_GEMINI, "should-fail") == 0);

    CHECK(setenv("AGEMIR_CREDENTIALS_FILE", creds_path, 1) == 0);
    unlink(creds_path);
    rmdir(tmpdir);
    env_restore(&saved_ag);
    env_restore(&saved_oai);
    env_restore(&saved_gem);
    env_restore(&saved_creds);
}

static void test_simulation_mode_online_fails_without_hook(void) {
#if !OLLAMA_ENABLED
    provider_set_transport_hook(NULL, NULL);
    CHECK(provider_has_transport_hook() == 0);

    ProviderConfig cfg;
    ProviderRequest req;
    ProviderResponse resp;
    memset(&req, 0, sizeof(req));
    req.user_prompt = "Hello";

    /* Online provider fails cleanly without hook in simulation build */
    provider_config_init(&cfg, PROVIDER_GEMINI);
    snprintf(cfg.api_key, sizeof(cfg.api_key), "gem-sim-key");
    CHECK(provider_complete(&cfg, &req, &resp) == 0);
    CHECK(resp.ok == 0);
    CHECK(strstr(resp.error, "simulation") != NULL);
    provider_response_free(&resp);

    /* Ollama without schema returns canned simulated response */
    provider_config_init(&cfg, PROVIDER_OLLAMA);
    CHECK(provider_complete(&cfg, &req, &resp) == 1);
    CHECK(resp.ok == 1);
    CHECK(resp.text != NULL && resp.text[0] != '\0');
    provider_response_free(&resp);

    /* Ollama with schema fails cleanly without hook in simulation build */
    req.json_schema = "{\"type\":\"object\"}";
    CHECK(provider_complete(&cfg, &req, &resp) == 0);
    CHECK(resp.ok == 0);
    provider_response_free(&resp);

    /* Unload is a clean no-op in simulation build without hook */
    CHECK(provider_unload_model(&cfg) == 1);
#else
    puts("simulation-only check skipped (OLLAMA_ENABLED=1)");
#endif
}

int main(void) {
    test_helpers_and_defaults();
    test_ollama_request_and_response();
    test_gemini_interactions_contract();
    test_openai_contract_and_json_object_fallback();
    test_anthropic_messages_contract();
    test_provider_http_errors_and_redaction();
    test_credentials_store_permissions_and_precedence();
    test_simulation_mode_online_fails_without_hook();
    puts("provider: passed");
    return 0;
}
