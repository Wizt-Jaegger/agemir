#ifndef PROVIDER_H
#define PROVIDER_H

#include "utils.h"

#include <cJSON.h>
#include <curl/curl.h>
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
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

#if defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L && !defined(__STDC_NO_ATOMICS__)
#include <stdatomic.h>
#define PROVIDER_HAS_C11_ATOMICS 1
#else
#define PROVIDER_HAS_C11_ATOMICS 0
#endif

#define PROVIDER_MAX_RESPONSE_BYTES (16u * 1024u * 1024u)
#define PROVIDER_MAX_API_KEY_LEN 255u
#define PROVIDER_DEFAULT_TIMEOUT_SEC 120L
#define PROVIDER_DEFAULT_NUM_CTX 8192
#define PROVIDER_DEFAULT_MAX_OUTPUT_TOKENS 4096
#define PROVIDER_DEFAULT_KEEP_ALIVE_SEC 300
#define PROVIDER_GEMINI_API_REVISION "2026-05-20"
#define PROVIDER_ANTHROPIC_VERSION "2023-06-01"

typedef enum ProviderKind {
    PROVIDER_OLLAMA = 0,
    PROVIDER_GEMINI = 1,
    PROVIDER_OPENAI = 2,
    PROVIDER_ANTHROPIC = 3
} ProviderKind;

typedef struct ProviderConfig {
    ProviderKind kind;
    char base_url[256];
    char model[128];
    char api_key[256];
    long timeout_seconds;
    int num_ctx;
    int max_output_tokens;
    int keep_alive_seconds;
} ProviderConfig;

typedef struct ProviderRequest {
    const char *system_prompt;
    const char *user_prompt;
    const char *json_schema;
    const char *schema_name;
    const char *stage_label;
    int max_output_tokens_override;
} ProviderRequest;

typedef struct ProviderResponse {
    int ok;
    char *text;
    long http_status;
    int prompt_tokens;
    int output_tokens;
    long long eval_duration_ns;
    int used_fallback;
    char error[512];
} ProviderResponse;

typedef int (*ProviderTransportFn)(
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

static ProviderTransportFn g_provider_transport_hook = NULL;
static void *g_provider_transport_ctx = NULL;

typedef struct ProviderDynBuf {
    char *data;
    size_t len;
    size_t cap;
} ProviderDynBuf;

static inline char *provider_strdup(const char *s) {
    if (!s) return NULL;
    size_t n = strlen(s);
    char *copy = (char *)malloc(n + 1u);
    if (!copy) return NULL;
    memcpy(copy, s, n + 1u);
    return copy;
}

static inline int provider_dynbuf_append(ProviderDynBuf *buf, const char *data, size_t len) {
    if (!buf || (!data && len > 0)) return 0;
    if (len == 0) return 1;
    if (len > PROVIDER_MAX_RESPONSE_BYTES || buf->len > PROVIDER_MAX_RESPONSE_BYTES - len) {
        return 0;
    }
    size_t needed = buf->len + len + 1u;
    if (needed > buf->cap) {
        size_t new_cap = buf->cap ? buf->cap : 256u;
        while (new_cap < needed) {
            if (new_cap > (PROVIDER_MAX_RESPONSE_BYTES + 1u) / 2u) {
                new_cap = PROVIDER_MAX_RESPONSE_BYTES + 1u;
                break;
            }
            new_cap *= 2u;
        }
        if (new_cap < needed) return 0;
        char *grown = (char *)realloc(buf->data, new_cap);
        if (!grown) return 0;
        buf->data = grown;
        buf->cap = new_cap;
    }
    memcpy(buf->data + buf->len, data, len);
    buf->len += len;
    buf->data[buf->len] = '\0';
    return 1;
}

static inline int provider_strcasecmp(const char *a, const char *b) {
    if (!a || !b) return a == b ? 0 : (a ? 1 : -1);
    while (*a && *b) {
        int ca = tolower((unsigned char)*a);
        int cb = tolower((unsigned char)*b);
        if (ca != cb) return ca - cb;
        a++;
        b++;
    }
    return tolower((unsigned char)*a) - tolower((unsigned char)*b);
}

static inline int provider_strcasestr_bool(const char *haystack, const char *needle) {
    if (!haystack || !needle || !needle[0]) return 0;
    size_t nlen = strlen(needle);
    for (const char *p = haystack; *p; p++) {
        size_t i = 0;
        while (i < nlen && p[i] &&
               tolower((unsigned char)p[i]) == tolower((unsigned char)needle[i])) {
            i++;
        }
        if (i == nlen) return 1;
    }
    return 0;
}

static inline int provider_starts_with_ci(const char *s, const char *prefix) {
    if (!s || !prefix) return 0;
    while (*prefix) {
        if (!*s || tolower((unsigned char)*s) != tolower((unsigned char)*prefix)) {
            return 0;
        }
        s++;
        prefix++;
    }
    return 1;
}

static inline void provider_strip_trailing_slashes(char *url) {
    if (!url) return;
    size_t len = strlen(url);
    while (len > 0 && url[len - 1u] == '/') {
        url[--len] = '\0';
    }
}

static inline void provider_set_error(char *buf, size_t size, const char *msg) {
    if (!buf || size == 0) return;
    snprintf(buf, size, "%s", msg ? msg : "unknown error");
}

static inline void provider_redact_secret_buf(char *text, size_t size, const char *secret) {
    static const char PLACEHOLDER[] = "[REDACTED]";
    static const size_t PLACEHOLDER_LEN = sizeof(PLACEHOLDER) - 1u;

    if (!text || size == 0 || !secret) return;
    size_t slen = strlen(secret);
    if (slen < 4u) return;

    char *out = (char *)malloc(size);
    if (!out) {
        /* Safe fallback if OOM: overwrite matching secret characters in place. */
        char *hit = text;
        while ((hit = strstr(hit, secret)) != NULL) {
            memset(hit, '*', slen);
            hit += slen;
        }
        return;
    }

    size_t src = 0;
    size_t dst = 0;
    size_t max_dst = size - 1u;
    int changed = 0;

    while (text[src] != '\0' && dst < max_dst) {
        if (strncmp(text + src, secret, slen) == 0) {
            size_t copy_len = PLACEHOLDER_LEN;
            if (copy_len > max_dst - dst) copy_len = max_dst - dst;
            memcpy(out + dst, PLACEHOLDER, copy_len);
            dst += copy_len;
            src += slen;
            changed = 1;
        } else {
            out[dst++] = text[src++];
        }
    }
    if (changed) {
        out[dst] = '\0';
        memcpy(text, out, dst + 1u);
    }
    free(out);
}

static inline void provider_copy_redacted_snippet(const char *src, char *out,
                                                  size_t out_size,
                                                  const char *secret) {
    static const char PLACEHOLDER[] = "[REDACTED]";
    static const size_t PLACEHOLDER_LEN = sizeof(PLACEHOLDER) - 1u;

    if (!out || out_size == 0) return;
    out[0] = '\0';
    if (!src) return;

    size_t slen = secret ? strlen(secret) : 0u;
    int redact = (slen >= 4u);
    size_t max_dst = out_size - 1u;
    size_t si = 0;
    size_t di = 0;

    while (src[si] != '\0' && di < max_dst) {
        if (redact && strncmp(src + si, secret, slen) == 0) {
            if (PLACEHOLDER_LEN > max_dst - di) {
                break;
            }
            memcpy(out + di, PLACEHOLDER, PLACEHOLDER_LEN);
            di += PLACEHOLDER_LEN;
            si += slen;
        } else {
            out[di++] = src[si++];
        }
    }
    out[di] = '\0';
}

static inline const char *provider_api_key_env_name(ProviderKind kind) {
    switch (kind) {
        case PROVIDER_GEMINI: return "GEMINI_API_KEY";
        case PROVIDER_OPENAI: return "OPENAI_API_KEY";
        case PROVIDER_ANTHROPIC: return "ANTHROPIC_API_KEY";
        case PROVIDER_OLLAMA:
        default:
            return NULL;
    }
}

static inline const char *provider_cred_key_name(ProviderKind kind) {
    switch (kind) {
        case PROVIDER_GEMINI: return "gemini_api_key";
        case PROVIDER_OPENAI: return "openai_api_key";
        case PROVIDER_ANTHROPIC: return "anthropic_api_key";
        case PROVIDER_OLLAMA:
        default:
            return NULL;
    }
}

static inline int provider_copy_env_key(const char *env_name, char *out, size_t size) {
    if (!env_name || !out || size == 0) return 0;
    const char *val = getenv(env_name);
    if (!val || !val[0]) return 0;
    size_t len = strlen(val);
    if (len >= size) return 0;
    memcpy(out, val, len + 1u);
    return 1;
}

static inline int provider_write_all_fd(int fd, const char *data, size_t len) {
    size_t offset = 0;
    while (offset < len) {
#if defined(_WIN32)
        int chunk = _write(fd, data + offset, (unsigned int)(len - offset));
        if (chunk <= 0) return 0;
        offset += (size_t)chunk;
#else
        ssize_t chunk = write(fd, data + offset, len - offset);
        if (chunk < 0) {
            if (errno == EINTR) continue;
            return 0;
        }
        offset += (size_t)chunk;
#endif
    }
    return 1;
}

static inline size_t provider_curl_write_cb(void *ptr, size_t size, size_t nmemb, void *userdata) {
    ProviderDynBuf *buf = (ProviderDynBuf *)userdata;
    if (!buf || size == 0 || nmemb == 0) return 0;
    if (nmemb > PROVIDER_MAX_RESPONSE_BYTES / size) return 0;
    size_t total = size * nmemb;
    if (!provider_dynbuf_append(buf, (const char *)ptr, total)) return 0;
    return total;
}

static inline void provider_ensure_curl_init(void) {
#if PROVIDER_HAS_C11_ATOMICS
    static atomic_int state = 0; /* 0 = uninit, 1 = initializing, 2 = ready */
    int current = atomic_load(&state);
    if (current == 2) return;
    int expected = 0;
    if (atomic_compare_exchange_strong(&state, &expected, 1)) {
        curl_global_init(CURL_GLOBAL_DEFAULT);
        atomic_store(&state, 2);
    } else {
        while (atomic_load(&state) != 2) {
            /* spin briefly while initializing */
        }
    }
#else
    static int initialized = 0;
    if (!initialized) {
        curl_global_init(CURL_GLOBAL_DEFAULT);
        initialized = 1;
    }
#endif
}

static inline int provider_curl_transport(const char *method, const char *url,
                                          const char *const *headers,
                                          size_t header_count,
                                          const char *body,
                                          long timeout_seconds,
                                          long *out_http_status,
                                          char **out_body,
                                          char *out_error,
                                          size_t error_size,
                                          void *ctx) {
    (void)ctx;
    if (out_http_status) *out_http_status = 0;
    if (out_body) *out_body = NULL;
    if (out_error && error_size > 0) out_error[0] = '\0';

    if (!url || !url[0]) {
        provider_set_error(out_error, error_size, "Missing request URL.");
        return -1;
    }

    provider_ensure_curl_init();
    CURL *curl = curl_easy_init();
    if (!curl) {
        provider_set_error(out_error, error_size, "Failed to initialize libcurl.");
        return -1;
    }

    struct curl_slist *header_list = NULL;
    for (size_t i = 0; i < header_count; i++) {
        if (!headers || !headers[i]) continue;
        struct curl_slist *next = curl_slist_append(header_list, headers[i]);
        if (!next) {
            curl_slist_free_all(header_list);
            curl_easy_cleanup(curl);
            provider_set_error(out_error, error_size, "Out of memory building HTTP headers.");
            return -1;
        }
        header_list = next;
    }

    ProviderDynBuf resp_buf = {NULL, 0, 0};
    char curl_err[CURL_ERROR_SIZE];
    curl_err[0] = '\0';

    long effective_timeout = timeout_seconds > 0 ? timeout_seconds : PROVIDER_DEFAULT_TIMEOUT_SEC;
    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_CUSTOMREQUEST, (method && method[0]) ? method : "POST");
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, header_list);
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, body ? body : "");
    curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE_LARGE,
                     (curl_off_t)(body ? strlen(body) : 0u));
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, effective_timeout);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 0L);
#if defined(LIBCURL_VERSION_NUM) && LIBCURL_VERSION_NUM >= 0x075500
    if (curl_easy_setopt(curl, CURLOPT_PROTOCOLS_STR, "http,https") != CURLE_OK) {
        curl_slist_free_all(header_list);
        curl_easy_cleanup(curl);
        provider_set_error(out_error, error_size, "Failed to restrict libcurl protocols.");
        return -1;
    }
#elif defined(CURLPROTO_HTTP)
    if (curl_easy_setopt(curl, CURLOPT_PROTOCOLS,
                         (long)(CURLPROTO_HTTP | CURLPROTO_HTTPS)) != CURLE_OK) {
        curl_slist_free_all(header_list);
        curl_easy_cleanup(curl);
        provider_set_error(out_error, error_size, "Failed to restrict libcurl protocols.");
        return -1;
    }
#endif
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "Agemir/1.0");
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, provider_curl_write_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &resp_buf);
    curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, curl_err);

    CURLcode res = curl_easy_perform(curl);
    long status = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);

    curl_slist_free_all(header_list);
    curl_easy_cleanup(curl);

    if (out_http_status) *out_http_status = status;

    if (res != CURLE_OK) {
        free(resp_buf.data);
        provider_set_error(out_error, error_size,
                           curl_err[0] ? curl_err : curl_easy_strerror(res));
        return -1;
    }

    if (out_body) {
        *out_body = resp_buf.data ? resp_buf.data : provider_strdup("");
    } else {
        free(resp_buf.data);
    }
    return 0;
}

static inline int provider_dispatch(const char *method, const char *url,
                                    const char *const *headers,
                                    size_t header_count,
                                    const char *body,
                                    long timeout_seconds,
                                    long *out_http_status,
                                    char **out_body,
                                    char *out_error,
                                    size_t error_size) {
    if (g_provider_transport_hook) {
        return g_provider_transport_hook(method, url, headers, header_count,
                                         body, timeout_seconds,
                                         out_http_status, out_body,
                                         out_error, error_size,
                                         g_provider_transport_ctx);
    }
    return provider_curl_transport(method, url, headers, header_count,
                                   body, timeout_seconds,
                                   out_http_status, out_body,
                                   out_error, error_size, NULL);
}

static inline int provider_build_url(const ProviderConfig *cfg, char *out, size_t size,
                                     int *out_is_custom) {
    if (!cfg || !out || size == 0) return 0;
    if (out_is_custom) *out_is_custom = 0;

    char base[384];
    const char *raw_base = NULL;
    const char *default_base = NULL;

    switch (cfg->kind) {
        case PROVIDER_OLLAMA: {
            const char *env_host = getenv("OLLAMA_HOST");
            default_base = "http://127.0.0.1:11434";
            if (env_host && env_host[0]) {
                raw_base = env_host;
            } else if (cfg->base_url[0]) {
                raw_base = cfg->base_url;
            } else {
                raw_base = default_base;
            }
            int written;
            if (!provider_starts_with_ci(raw_base, "http://") &&
                !provider_starts_with_ci(raw_base, "https://")) {
                written = snprintf(base, sizeof(base), "http://%s", raw_base);
            } else {
                written = snprintf(base, sizeof(base), "%s", raw_base);
            }
            if (written < 0 || (size_t)written >= sizeof(base)) return 0;
            provider_strip_trailing_slashes(base);
            if (out_is_custom) *out_is_custom = strcmp(base, default_base) != 0;
            written = snprintf(out, size, "%s/api/chat", base);
            return written > 0 && (size_t)written < size;
        }
        case PROVIDER_GEMINI:
            default_base = "https://generativelanguage.googleapis.com";
            raw_base = cfg->base_url[0] ? cfg->base_url : default_base;
            if (snprintf(base, sizeof(base), "%s", raw_base) >= (int)sizeof(base)) return 0;
            provider_strip_trailing_slashes(base);
            if (out_is_custom) *out_is_custom = strcmp(base, default_base) != 0;
            {
                int written = snprintf(out, size, "%s/v1beta/interactions", base);
                return written > 0 && (size_t)written < size;
            }
        case PROVIDER_OPENAI:
            default_base = "https://api.openai.com/v1";
            raw_base = cfg->base_url[0] ? cfg->base_url : default_base;
            if (snprintf(base, sizeof(base), "%s", raw_base) >= (int)sizeof(base)) return 0;
            provider_strip_trailing_slashes(base);
            if (out_is_custom) *out_is_custom = strcmp(base, default_base) != 0;
            {
                int written = snprintf(out, size, "%s/chat/completions", base);
                return written > 0 && (size_t)written < size;
            }
        case PROVIDER_ANTHROPIC:
            default_base = "https://api.anthropic.com";
            raw_base = cfg->base_url[0] ? cfg->base_url : default_base;
            if (snprintf(base, sizeof(base), "%s", raw_base) >= (int)sizeof(base)) return 0;
            provider_strip_trailing_slashes(base);
            if (out_is_custom) *out_is_custom = strcmp(base, default_base) != 0;
            {
                int written = snprintf(out, size, "%s/v1/messages", base);
                return written > 0 && (size_t)written < size;
            }
        default:
            return 0;
    }
}

static inline int provider_extract_ollama(const cJSON *json, ProviderResponse *resp) {
    const cJSON *msg = cJSON_GetObjectItemCaseSensitive(json, "message");
    const cJSON *content = cJSON_IsObject(msg)
                               ? cJSON_GetObjectItemCaseSensitive(msg, "content")
                               : NULL;
    if (!cJSON_IsString(content) || !content->valuestring) return 0;
    resp->text = provider_strdup(content->valuestring);
    if (!resp->text) return 0;

    const cJSON *prompt_eval = cJSON_GetObjectItemCaseSensitive(json, "prompt_eval_count");
    if (cJSON_IsNumber(prompt_eval)) resp->prompt_tokens = prompt_eval->valueint;

    const cJSON *eval_count = cJSON_GetObjectItemCaseSensitive(json, "eval_count");
    if (cJSON_IsNumber(eval_count)) resp->output_tokens = eval_count->valueint;

    const cJSON *eval_dur = cJSON_GetObjectItemCaseSensitive(json, "eval_duration");
    if (cJSON_IsNumber(eval_dur)) resp->eval_duration_ns = (long long)eval_dur->valuedouble;
    return 1;
}

static inline int provider_extract_gemini(const cJSON *json, ProviderResponse *resp) {
    const cJSON *steps = cJSON_GetObjectItemCaseSensitive(json, "steps");
    if (!cJSON_IsArray(steps)) return 0;

    ProviderDynBuf buf = {NULL, 0, 0};
    int found_text = 0;
    const cJSON *step = NULL;
    cJSON_ArrayForEach(step, steps) {
        if (!cJSON_IsObject(step)) continue;
        const cJSON *stype = cJSON_GetObjectItemCaseSensitive(step, "type");
        if (!cJSON_IsString(stype) || strcmp(stype->valuestring, "model_output") != 0) {
            continue;
        }
        const cJSON *content = cJSON_GetObjectItemCaseSensitive(step, "content");
        if (!cJSON_IsArray(content)) continue;
        const cJSON *part = NULL;
        cJSON_ArrayForEach(part, content) {
            if (!cJSON_IsObject(part)) continue;
            const cJSON *ptype = cJSON_GetObjectItemCaseSensitive(part, "type");
            const cJSON *ptext = cJSON_GetObjectItemCaseSensitive(part, "text");
            if (cJSON_IsString(ptype) && strcmp(ptype->valuestring, "text") == 0 &&
                cJSON_IsString(ptext) && ptext->valuestring) {
                if (!provider_dynbuf_append(&buf, ptext->valuestring, strlen(ptext->valuestring))) {
                    free(buf.data);
                    return 0;
                }
                found_text = 1;
            }
        }
    }
    if (!found_text || !buf.data) {
        free(buf.data);
        return 0;
    }
    resp->text = buf.data;
    return 1;
}

static inline int provider_extract_openai(const cJSON *json, ProviderResponse *resp) {
    const cJSON *choices = cJSON_GetObjectItemCaseSensitive(json, "choices");
    if (!cJSON_IsArray(choices) || cJSON_GetArraySize(choices) <= 0) return 0;
    const cJSON *first = cJSON_GetArrayItem(choices, 0);
    if (!cJSON_IsObject(first)) return 0;
    const cJSON *msg = cJSON_GetObjectItemCaseSensitive(first, "message");
    if (!cJSON_IsObject(msg)) return 0;
    const cJSON *content = cJSON_GetObjectItemCaseSensitive(msg, "content");
    if (!cJSON_IsString(content) || !content->valuestring) return 0;
    resp->text = provider_strdup(content->valuestring);
    return resp->text != NULL;
}

static inline int provider_extract_anthropic(const cJSON *json, ProviderResponse *resp) {
    const cJSON *content = cJSON_GetObjectItemCaseSensitive(json, "content");
    if (!cJSON_IsArray(content)) return 0;

    ProviderDynBuf buf = {NULL, 0, 0};
    int found_text = 0;
    const cJSON *block = NULL;
    cJSON_ArrayForEach(block, content) {
        if (!cJSON_IsObject(block)) continue;
        const cJSON *btype = cJSON_GetObjectItemCaseSensitive(block, "type");
        const cJSON *btext = cJSON_GetObjectItemCaseSensitive(block, "text");
        if (cJSON_IsString(btype) && strcmp(btype->valuestring, "text") == 0 &&
            cJSON_IsString(btext) && btext->valuestring) {
            if (!provider_dynbuf_append(&buf, btext->valuestring, strlen(btext->valuestring))) {
                free(buf.data);
                return 0;
            }
            found_text = 1;
        }
    }
    if (!found_text || !buf.data) {
        free(buf.data);
        return 0;
    }
    resp->text = buf.data;
    return 1;
}

static inline cJSON *provider_build_request_json(const ProviderConfig *cfg,
                                                 const ProviderRequest *req,
                                                 const char *model,
                                                 int effective_max_tokens,
                                                 cJSON *schema_obj) {
    cJSON *root = cJSON_CreateObject();
    if (!root) return NULL;

    if (!cJSON_AddStringToObject(root, "model", model)) {
        cJSON_Delete(root);
        return NULL;
    }

    switch (cfg->kind) {
        case PROVIDER_OLLAMA: {
            cJSON *messages = cJSON_AddArrayToObject(root, "messages");
            if (!messages) goto fail;
            if (req->system_prompt && req->system_prompt[0]) {
                cJSON *sys_msg = cJSON_CreateObject();
                if (!sys_msg) goto fail;
                cJSON_AddStringToObject(sys_msg, "role", "system");
                cJSON_AddStringToObject(sys_msg, "content", req->system_prompt);
                cJSON_AddItemToArray(messages, sys_msg);
            }
            {
                cJSON *user_msg = cJSON_CreateObject();
                if (!user_msg) goto fail;
                cJSON_AddStringToObject(user_msg, "role", "user");
                cJSON_AddStringToObject(user_msg, "content",
                                        req->user_prompt ? req->user_prompt : "");
                cJSON_AddItemToArray(messages, user_msg);
            }
            cJSON_AddBoolToObject(root, "stream", 0);
            {
                cJSON *opts = cJSON_AddObjectToObject(root, "options");
                if (!opts) goto fail;
                cJSON_AddNumberToObject(opts, "num_ctx",
                                        cfg->num_ctx > 0 ? cfg->num_ctx : PROVIDER_DEFAULT_NUM_CTX);
                cJSON_AddNumberToObject(opts, "temperature", 0.1);
            }
            if (cfg->keep_alive_seconds == 0) {
                cJSON_AddNumberToObject(root, "keep_alive", 0);
            } else if (cfg->keep_alive_seconds > 0) {
                char ka[32];
                if (cfg->keep_alive_seconds % 60 == 0) {
                    snprintf(ka, sizeof(ka), "%dm", cfg->keep_alive_seconds / 60);
                } else {
                    snprintf(ka, sizeof(ka), "%ds", cfg->keep_alive_seconds);
                }
                cJSON_AddStringToObject(root, "keep_alive", ka);
            }
            if (schema_obj) {
                cJSON *dup = cJSON_Duplicate(schema_obj, 1);
                if (!dup) goto fail;
                cJSON_AddItemToObject(root, "format", dup);
                cJSON_AddBoolToObject(root, "think", 0);
            }
            break;
        }
        case PROVIDER_GEMINI: {
            if (req->system_prompt && req->system_prompt[0]) {
                cJSON_AddStringToObject(root, "system_instruction", req->system_prompt);
            }
            cJSON_AddStringToObject(root, "input", req->user_prompt ? req->user_prompt : "");
            {
                cJSON *gcfg = cJSON_AddObjectToObject(root, "generation_config");
                if (!gcfg) goto fail;
                cJSON_AddNumberToObject(gcfg, "max_output_tokens", effective_max_tokens);
            }
            if (schema_obj) {
                cJSON *rf = cJSON_AddObjectToObject(root, "response_format");
                cJSON *dup = cJSON_Duplicate(schema_obj, 1);
                if (!rf || !dup) {
                    cJSON_Delete(dup);
                    goto fail;
                }
                cJSON_AddStringToObject(rf, "type", "text");
                cJSON_AddStringToObject(rf, "mime_type", "application/json");
                cJSON_AddItemToObject(rf, "schema", dup);
            }
            break;
        }
        case PROVIDER_OPENAI: {
            cJSON *messages = cJSON_AddArrayToObject(root, "messages");
            if (!messages) goto fail;
            if (req->system_prompt && req->system_prompt[0]) {
                cJSON *sys_msg = cJSON_CreateObject();
                if (!sys_msg) goto fail;
                cJSON_AddStringToObject(sys_msg, "role", "system");
                cJSON_AddStringToObject(sys_msg, "content", req->system_prompt);
                cJSON_AddItemToArray(messages, sys_msg);
            }
            {
                cJSON *user_msg = cJSON_CreateObject();
                if (!user_msg) goto fail;
                cJSON_AddStringToObject(user_msg, "role", "user");
                cJSON_AddStringToObject(user_msg, "content",
                                        req->user_prompt ? req->user_prompt : "");
                cJSON_AddItemToArray(messages, user_msg);
            }
            cJSON_AddNumberToObject(root, "max_tokens", effective_max_tokens);
            if (schema_obj) {
                cJSON *rf = cJSON_AddObjectToObject(root, "response_format");
                cJSON *js = rf ? cJSON_AddObjectToObject(rf, "json_schema") : NULL;
                cJSON *dup = cJSON_Duplicate(schema_obj, 1);
                if (!rf || !js || !dup) {
                    cJSON_Delete(dup);
                    goto fail;
                }
                cJSON_AddStringToObject(rf, "type", "json_schema");
                cJSON_AddStringToObject(js, "name",
                                        (req->schema_name && req->schema_name[0])
                                            ? req->schema_name
                                            : "response");
                cJSON_AddBoolToObject(js, "strict", 1);
                cJSON_AddItemToObject(js, "schema", dup);
            }
            break;
        }
        case PROVIDER_ANTHROPIC: {
            cJSON_AddNumberToObject(root, "max_tokens", effective_max_tokens);
            if (req->system_prompt && req->system_prompt[0]) {
                cJSON_AddStringToObject(root, "system", req->system_prompt);
            }
            {
                cJSON *messages = cJSON_AddArrayToObject(root, "messages");
                cJSON *user_msg = cJSON_CreateObject();
                if (!messages || !user_msg) {
                    cJSON_Delete(user_msg);
                    goto fail;
                }
                cJSON_AddStringToObject(user_msg, "role", "user");
                cJSON_AddStringToObject(user_msg, "content",
                                        req->user_prompt ? req->user_prompt : "");
                cJSON_AddItemToArray(messages, user_msg);
            }
            if (schema_obj) {
                cJSON *oc = cJSON_AddObjectToObject(root, "output_config");
                cJSON *fmt = oc ? cJSON_AddObjectToObject(oc, "format") : NULL;
                cJSON *dup = cJSON_Duplicate(schema_obj, 1);
                if (!oc || !fmt || !dup) {
                    cJSON_Delete(dup);
                    goto fail;
                }
                cJSON_AddStringToObject(fmt, "type", "json_schema");
                cJSON_AddItemToObject(fmt, "schema", dup);
            }
            break;
        }
        default:
            goto fail;
    }

    return root;

fail:
    cJSON_Delete(root);
    return NULL;
}

const char *provider_kind_name(ProviderKind kind) {
    switch (kind) {
        case PROVIDER_OLLAMA: return "ollama";
        case PROVIDER_GEMINI: return "gemini";
        case PROVIDER_OPENAI: return "openai";
        case PROVIDER_ANTHROPIC: return "anthropic";
        default: return "unknown";
    }
}

int provider_kind_from_name(const char *name, ProviderKind *out_kind) {
    if (!name || !name[0] || !out_kind) return 0;
    if (provider_strcasecmp(name, "ollama") == 0) {
        *out_kind = PROVIDER_OLLAMA;
        return 1;
    }
    if (provider_strcasecmp(name, "gemini") == 0) {
        *out_kind = PROVIDER_GEMINI;
        return 1;
    }
    if (provider_strcasecmp(name, "openai") == 0) {
        *out_kind = PROVIDER_OPENAI;
        return 1;
    }
    if (provider_strcasecmp(name, "anthropic") == 0) {
        *out_kind = PROVIDER_ANTHROPIC;
        return 1;
    }
    return 0;
}

const char *provider_default_model(ProviderKind kind) {
    switch (kind) {
        case PROVIDER_GEMINI: return "gemini-4-hydrogen";
        case PROVIDER_OPENAI: return "gpt-4o-mini";
        case PROVIDER_ANTHROPIC: return "claude-sonnet-4-5";
        case PROVIDER_OLLAMA:
        default:
            return "";
    }
}

const char *provider_default_base_url(ProviderKind kind) {
    switch (kind) {
        case PROVIDER_GEMINI: return "https://generativelanguage.googleapis.com";
        case PROVIDER_OPENAI: return "https://api.openai.com/v1";
        case PROVIDER_ANTHROPIC: return "https://api.anthropic.com";
        case PROVIDER_OLLAMA:
        default:
            return "http://127.0.0.1:11434";
    }
}

void provider_config_init(ProviderConfig *cfg, ProviderKind kind) {
    if (!cfg) return;
    memset(cfg, 0, sizeof(*cfg));
    cfg->kind = kind;
    snprintf(cfg->base_url, sizeof(cfg->base_url), "%s", provider_default_base_url(kind));
    snprintf(cfg->model, sizeof(cfg->model), "%s", provider_default_model(kind));
    cfg->timeout_seconds = PROVIDER_DEFAULT_TIMEOUT_SEC;
    cfg->num_ctx = PROVIDER_DEFAULT_NUM_CTX;
    cfg->max_output_tokens = PROVIDER_DEFAULT_MAX_OUTPUT_TOKENS;
    cfg->keep_alive_seconds = PROVIDER_DEFAULT_KEEP_ALIVE_SEC;
}

int provider_resolve_api_key(ProviderKind kind, char *out, size_t size) {
    if (!out || size == 0) return 0;
    out[0] = '\0';
    if (kind == PROVIDER_OLLAMA) return 0;

    const char *env_name = provider_api_key_env_name(kind);
    const char *cred_key = provider_cred_key_name(kind);
    if (!env_name || !cred_key) return 0;

    if (provider_copy_env_key(env_name, out, size)) return 1;
    if (provider_copy_env_key("AGEMIR_API_KEY", out, size)) return 1;

    char creds_path[512];
    agemir_credentials_path_buf(creds_path, sizeof(creds_path));
    if (!creds_path[0]) return 0;

    if (kv_get(creds_path, cred_key, out, size) && out[0] != '\0') {
        return 1;
    }
    out[0] = '\0';
    return 0;
}

int provider_store_api_key(ProviderKind kind, const char *key) {
    const char *cred_key = provider_cred_key_name(kind);
    if (!cred_key || !key) return 0;

    size_t key_len = strlen(key);
    if (key_len > PROVIDER_MAX_API_KEY_LEN) return 0;
    for (size_t i = 0; i < key_len; i++) {
        if (key[i] == '\r' || key[i] == '\n') return 0;
    }

    char creds_path[512];
    agemir_credentials_path_buf(creds_path, sizeof(creds_path));
    if (!creds_path[0]) return 0;

    make_parent_dirs(creds_path);

    char tmp_path[544];
    int tw = snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", creds_path);
    if (tw < 0 || (size_t)tw >= sizeof(tmp_path)) return 0;

    ProviderDynBuf content = {NULL, 0, 0};
    size_t cred_key_len = strlen(cred_key);

    errno = 0;
    FILE *in = fopen(creds_path, "r");
    if (!in && errno != ENOENT) {
        return 0;
    }
    if (in) {
        char line[CONFIG_LINE];
        while (fgets(line, sizeof(line), in)) {
            int is_target = strncmp(line, cred_key, cred_key_len) == 0 &&
                            line[cred_key_len] == ':';
            if (is_target) continue;
            size_t llen = strlen(line);
            if (!provider_dynbuf_append(&content, line, llen)) {
                fclose(in);
                free(content.data);
                return 0;
            }
            if (llen > 0 && line[llen - 1u] != '\n') {
                if (!provider_dynbuf_append(&content, "\n", 1u)) {
                    fclose(in);
                    free(content.data);
                    return 0;
                }
            }
        }
        int read_failed = ferror(in);
        fclose(in);
        if (read_failed) {
            free(content.data);
            return 0;
        }
    }

    if (key_len > 0) {
        char entry[CONFIG_LINE];
        int ew = snprintf(entry, sizeof(entry), "%s:%s\n", cred_key, key);
        if (ew < 0 || (size_t)ew >= sizeof(entry) ||
            !provider_dynbuf_append(&content, entry, (size_t)ew)) {
            free(content.data);
            return 0;
        }
    }

#if defined(_WIN32)
    int fd = _open(tmp_path, _O_WRONLY | _O_CREAT | _O_TRUNC | _O_BINARY,
                   _S_IREAD | _S_IWRITE);
#else
    int fd = open(tmp_path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
#endif
    if (fd < 0) {
        free(content.data);
        return 0;
    }

    int ok = 1;
#if !defined(_WIN32)
    if (fchmod(fd, 0600) != 0) ok = 0;
#endif
    if (ok && content.len > 0) {
        ok = provider_write_all_fd(fd, content.data, content.len);
    }
    free(content.data);

#if defined(_WIN32)
    if (_close(fd) != 0) ok = 0;
#else
    if (close(fd) != 0) ok = 0;
#endif

    if (!ok) {
        remove(tmp_path);
        return 0;
    }

#if defined(_WIN32)
    remove(creds_path);
#endif
    if (rename(tmp_path, creds_path) != 0) {
        remove(tmp_path);
        return 0;
    }
#if !defined(_WIN32)
    if (chmod(creds_path, 0600) != 0) {
        return 0;
    }
#endif
    return 1;
}

/*
 * Replaces all occurrences of `secret` (when strlen(secret) >= 4) in `text`
 * with "[REDACTED]" (10 bytes).
 *
 * IMPORTANT: Because this public signature has no buffer-size parameter,
 * callers passing a short secret (4 <= strlen(secret) < 10) MUST ensure
 * `text` has enough spare capacity for expansion (e.g., error[512]).
 * Internal callers in provider.h use the bounded provider_redact_secret_buf().
 */
void provider_redact_secret(char *text, const char *secret) {
    static const char PLACEHOLDER[] = "[REDACTED]";
    static const size_t PLACEHOLDER_LEN = sizeof(PLACEHOLDER) - 1u;

    if (!text || !secret) return;
    size_t slen = strlen(secret);
    if (slen < 4u) return;

    size_t count = 0;
    const char *scan = text;
    while ((scan = strstr(scan, secret)) != NULL) {
        count++;
        scan += slen;
    }
    if (count == 0) return;

    size_t orig_len = strlen(text);
    size_t new_len = orig_len - count * slen + count * PLACEHOLDER_LEN;
    char *buf = (char *)malloc(new_len + 1u);
    if (!buf) {
        char *hit = text;
        while ((hit = strstr(hit, secret)) != NULL) {
            memset(hit, '*', slen);
            hit += slen;
        }
        return;
    }

    size_t src = 0;
    size_t dst = 0;
    while (text[src] != '\0') {
        if (strncmp(text + src, secret, slen) == 0) {
            memcpy(buf + dst, PLACEHOLDER, PLACEHOLDER_LEN);
            dst += PLACEHOLDER_LEN;
            src += slen;
        } else {
            buf[dst++] = text[src++];
        }
    }
    buf[dst] = '\0';
    memcpy(text, buf, dst + 1u);
    free(buf);
}

void provider_set_transport_hook(ProviderTransportFn fn, void *ctx) {
    g_provider_transport_hook = fn;
    g_provider_transport_ctx = fn ? ctx : NULL;
}

int provider_has_transport_hook(void) {
    return g_provider_transport_hook != NULL ? 1 : 0;
}

void provider_response_free(ProviderResponse *resp) {
    if (!resp) return;
    free(resp->text);
    memset(resp, 0, sizeof(*resp));
}

int provider_complete(const ProviderConfig *cfg, const ProviderRequest *req,
                      ProviderResponse *resp) {
    if (!resp) return 0;
    memset(resp, 0, sizeof(*resp));

    if (!cfg || !req) {
        provider_set_error(resp->error, sizeof(resp->error), "Invalid provider request.");
        return 0;
    }

    int has_schema = (req->json_schema != NULL && req->json_schema[0] != '\0');

#if !OLLAMA_ENABLED
    if (!provider_has_transport_hook()) {
        if (cfg->kind != PROVIDER_OLLAMA) {
            provider_set_error(resp->error, sizeof(resp->error),
                               "Online provider disabled in simulation build (compile with -DOLLAMA_ENABLED=1).");
            return 0;
        }
        if (has_schema) {
            provider_set_error(resp->error, sizeof(resp->error),
                               "Structured Ollama request unavailable in simulation build.");
            return 0;
        }
        resp->text = provider_strdup("```text\nSimulated response\n```");
        if (!resp->text) {
            provider_set_error(resp->error, sizeof(resp->error), "Out of memory.");
            return 0;
        }
        resp->ok = 1;
        resp->http_status = 200;
        return 1;
    }
#endif

    char url[512];
    int is_custom_url = 0;
    if (!provider_build_url(cfg, url, sizeof(url), &is_custom_url)) {
        provider_set_error(resp->error, sizeof(resp->error), "Invalid provider URL.");
        return 0;
    }

    char effective_key[256];
    effective_key[0] = '\0';
    if (cfg->kind != PROVIDER_OLLAMA) {
        if (cfg->api_key[0]) {
            snprintf(effective_key, sizeof(effective_key), "%s", cfg->api_key);
        } else {
            provider_resolve_api_key(cfg->kind, effective_key, sizeof(effective_key));
        }
        if (!effective_key[0]) {
            if (cfg->kind != PROVIDER_OPENAI || !is_custom_url) {
                snprintf(resp->error, sizeof(resp->error),
                         "Missing API key for %s.", provider_kind_name(cfg->kind));
                return 0;
            }
        } else {
            for (size_t i = 0; effective_key[i] != '\0'; i++) {
                if (effective_key[i] == '\r' || effective_key[i] == '\n') {
                    provider_set_error(resp->error, sizeof(resp->error),
                                       "Invalid control character in API key.");
                    return 0;
                }
            }
        }
    }

    cJSON *schema_obj = NULL;
    if (has_schema) {
        schema_obj = cJSON_Parse(req->json_schema);
        if (!schema_obj) {
            provider_set_error(resp->error, sizeof(resp->error), "Invalid JSON schema.");
            return 0;
        }
    }

    const char *model = cfg->model[0] ? cfg->model : provider_default_model(cfg->kind);
    int effective_max_tokens = req->max_output_tokens_override > 0
                                   ? req->max_output_tokens_override
                                   : (cfg->max_output_tokens > 0
                                          ? cfg->max_output_tokens
                                          : PROVIDER_DEFAULT_MAX_OUTPUT_TOKENS);
    long timeout = cfg->timeout_seconds > 0 ? cfg->timeout_seconds : PROVIDER_DEFAULT_TIMEOUT_SEC;

    cJSON *req_json = provider_build_request_json(cfg, req, model, effective_max_tokens, schema_obj);
    cJSON_Delete(schema_obj);
    if (!req_json) {
        provider_set_error(resp->error, sizeof(resp->error), "Failed to build request JSON.");
        return 0;
    }

    char *body = cJSON_PrintUnformatted(req_json);
    if (!body) {
        cJSON_Delete(req_json);
        provider_set_error(resp->error, sizeof(resp->error), "Failed to serialize request JSON.");
        return 0;
    }

    char auth_hdr[320];
    const char *headers[4];
    size_t header_count = 0;
    headers[header_count++] = "Content-Type: application/json";

    if (cfg->kind == PROVIDER_GEMINI) {
        snprintf(auth_hdr, sizeof(auth_hdr), "x-goog-api-key: %s", effective_key);
        headers[header_count++] = auth_hdr;
        headers[header_count++] = "Api-Revision: " PROVIDER_GEMINI_API_REVISION;
    } else if (cfg->kind == PROVIDER_OPENAI) {
        if (effective_key[0]) {
            snprintf(auth_hdr, sizeof(auth_hdr), "Authorization: Bearer %s", effective_key);
            headers[header_count++] = auth_hdr;
        }
    } else if (cfg->kind == PROVIDER_ANTHROPIC) {
        snprintf(auth_hdr, sizeof(auth_hdr), "x-api-key: %s", effective_key);
        headers[header_count++] = auth_hdr;
        headers[header_count++] = "anthropic-version: " PROVIDER_ANTHROPIC_VERSION;
    }

    long status = 0;
    char *resp_body = NULL;
    char trans_err[512];
    trans_err[0] = '\0';

    int rc = provider_dispatch("POST", url, headers, header_count, body, timeout,
                               &status, &resp_body, trans_err, sizeof(trans_err));

    /* Single compatibility retry for OpenAI-compatible endpoints rejecting json_schema. */
    if (rc == 0 && cfg->kind == PROVIDER_OPENAI && has_schema && status == 400 &&
        resp_body &&
        (provider_strcasestr_bool(resp_body, "json_schema") ||
         provider_strcasestr_bool(resp_body, "response_format"))) {
        cJSON *fallback_rf = cJSON_CreateObject();
        if (fallback_rf && cJSON_AddStringToObject(fallback_rf, "type", "json_object")) {
            if (!cJSON_ReplaceItemInObjectCaseSensitive(req_json, "response_format", fallback_rf)) {
                cJSON_Delete(fallback_rf);
            } else {
                char *fallback_body = cJSON_PrintUnformatted(req_json);
                if (fallback_body) {
                    free(resp_body);
                    resp_body = NULL;
                    free(body);
                    body = fallback_body;
                    trans_err[0] = '\0';
                    resp->used_fallback = 1;
                    rc = provider_dispatch("POST", url, headers, header_count, body, timeout,
                                           &status, &resp_body, trans_err, sizeof(trans_err));
                }
            }
        } else {
            cJSON_Delete(fallback_rf);
        }
    }

    free(body);
    cJSON_Delete(req_json);
    resp->http_status = status;

    if (rc != 0) {
        provider_set_error(resp->error, sizeof(resp->error),
                           trans_err[0] ? trans_err : "Transport request failed.");
        provider_redact_secret_buf(resp->error, sizeof(resp->error), effective_key);
        free(resp_body);
        return 0;
    }

    if (status < 200 || status >= 300) {
        char snippet[381];
        if (resp_body && resp_body[0]) {
            provider_copy_redacted_snippet(resp_body, snippet, sizeof(snippet), effective_key);
        } else {
            snprintf(snippet, sizeof(snippet), "%s", "request failed");
        }
        snprintf(resp->error, sizeof(resp->error), "HTTP %ld: %s", status, snippet);
        provider_redact_secret_buf(resp->error, sizeof(resp->error), effective_key);
        free(resp_body);
        return 0;
    }

    if (!resp_body || !resp_body[0]) {
        provider_set_error(resp->error, sizeof(resp->error), "Empty response body.");
        free(resp_body);
        return 0;
    }

    cJSON *parsed = cJSON_Parse(resp_body);
    free(resp_body);
    if (!parsed) {
        provider_set_error(resp->error, sizeof(resp->error), "Malformed JSON response.");
        return 0;
    }

    int extracted = 0;
    switch (cfg->kind) {
        case PROVIDER_OLLAMA: extracted = provider_extract_ollama(parsed, resp); break;
        case PROVIDER_GEMINI: extracted = provider_extract_gemini(parsed, resp); break;
        case PROVIDER_OPENAI: extracted = provider_extract_openai(parsed, resp); break;
        case PROVIDER_ANTHROPIC: extracted = provider_extract_anthropic(parsed, resp); break;
        default: break;
    }
    cJSON_Delete(parsed);

    if (!extracted) {
        provider_set_error(resp->error, sizeof(resp->error),
                           "Response did not contain expected text content.");
        return 0;
    }

    resp->ok = 1;
    return 1;
}

int provider_unload_model(const ProviderConfig *cfg) {
    if (!cfg) return 0;
    if (cfg->kind != PROVIDER_OLLAMA) return 1;

#if !OLLAMA_ENABLED
    if (!provider_has_transport_hook()) return 1;
#endif

    char url[512];
    if (!provider_build_url(cfg, url, sizeof(url), NULL)) return 0;

    cJSON *root = cJSON_CreateObject();
    if (!root) return 0;
    const char *model = cfg->model[0] ? cfg->model : provider_default_model(PROVIDER_OLLAMA);
    cJSON_AddStringToObject(root, "model", model);
    cJSON_AddArrayToObject(root, "messages");
    cJSON_AddBoolToObject(root, "stream", 0);
    cJSON_AddNumberToObject(root, "keep_alive", 0);

    char *body = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!body) return 0;

    const char *headers[1] = {"Content-Type: application/json"};
    long status = 0;
    char *resp_body = NULL;
    char err[256];
    err[0] = '\0';
    long timeout = cfg->timeout_seconds > 0 ? cfg->timeout_seconds : 30L;
    int rc = provider_dispatch("POST", url, headers, 1u, body, timeout,
                               &status, &resp_body, err, sizeof(err));
    free(body);
    free(resp_body);
    return (rc == 0 && status >= 200 && status < 300) ? 1 : 0;
}

#endif
