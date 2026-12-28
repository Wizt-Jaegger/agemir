#define _POSIX_C_SOURCE 200809L

#include "../projectLibraries/agent.h"

#include <dirent.h>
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

static void remove_tree(const char *path) {
    struct stat st;
    if (lstat(path, &st) != 0) return;

    if (S_ISDIR(st.st_mode)) {
        DIR *dp = opendir(path);
        if (dp) {
            struct dirent *ent;
            while ((ent = readdir(dp)) != NULL) {
                if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) {
                    continue;
                }
                char child[2048];
                int n = snprintf(child, sizeof(child), "%s/%s", path, ent->d_name);
                CHECK(n > 0 && (size_t)n < sizeof(child));
                remove_tree(child);
            }
            closedir(dp);
        }
        rmdir(path);
    } else {
        unlink(path);
    }
}

static char *make_temp_dir(char *tmpl) {
    char *dir = mkdtemp(tmpl);
    CHECK(dir != NULL);
    return dir;
}

static void write_bytes(const char *path, const char *content) {
    make_parent_dirs(path);
    FILE *f = fopen(path, "wb");
    CHECK(f != NULL);
    size_t len = strlen(content);
    if (len > 0) {
        CHECK(fwrite(content, 1, len, f) == len);
    }
    CHECK(fclose(f) == 0);
}

static char *make_ollama_reply_json(const char *content) {
    cJSON *root = cJSON_CreateObject();
    CHECK(root != NULL);
    cJSON *msg = cJSON_AddObjectToObject(root, "message");
    CHECK(msg != NULL);
    cJSON_AddStringToObject(msg, "role", "assistant");
    cJSON_AddStringToObject(msg, "content", content);
    cJSON_AddBoolToObject(root, "done", 1);
    char *out = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    CHECK(out != NULL);
    return out;
}

static int is_unload_body(const char *body) {
    if (!body) return 0;
    cJSON *root = cJSON_Parse(body);
    if (!root) return 0;
    const cJSON *ka = cJSON_GetObjectItemCaseSensitive(root, "keep_alive");
    const cJSON *msgs = cJSON_GetObjectItemCaseSensitive(root, "messages");
    int unload = cJSON_IsNumber(ka) && ka->valueint == 0 &&
                 cJSON_IsArray(msgs) && cJSON_GetArraySize(msgs) == 0;
    cJSON_Delete(root);
    return unload;
}

static char *extract_user_prompt_from_body(const char *body) {
    CHECK(body != NULL);
    cJSON *root = cJSON_Parse(body);
    CHECK(root != NULL);
    const cJSON *msgs = cJSON_GetObjectItemCaseSensitive(root, "messages");
    CHECK(cJSON_IsArray(msgs));
    char *result = NULL;
    const cJSON *m = NULL;
    cJSON_ArrayForEach(m, msgs) {
        const cJSON *role = cJSON_GetObjectItemCaseSensitive(m, "role");
        const cJSON *content = cJSON_GetObjectItemCaseSensitive(m, "content");
        if (cJSON_IsString(role) && strcmp(role->valuestring, "user") == 0 &&
            cJSON_IsString(content) && content->valuestring) {
            result = provider_strdup(content->valuestring);
            break;
        }
    }
    cJSON_Delete(root);
    return result;
}

static int is_dir_present(const char *path) {
    struct stat st;
    return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

/* ============================================================================
 * Test 1: scaffold_project_dirs and list_project_files
 * ============================================================================ */
static void test_scaffold_and_project_file_tree(void) {
    char tmpl[] = "/tmp/agemir_builder_tree_XXXXXX";
    char *proj = make_temp_dir(tmpl);

    char ledger_path[1024];
    join_path(ledger_path, sizeof(ledger_path), proj, "tasks.txt");
    write_bytes(ledger_path,
                "# Build\n"
                "[ ]\tsrc/core/engine.c\t\ttrue\t\tCreate engine\n"
                "[ ]\tweb/assets/css/app.css\t\ttrue\t\tCreate styles\n"
                "[ ]\t../escape/bad.txt\t\ttrue\t\tMust be ignored\n"
                "[ ]\t/tmp/abs_escape_dir/bad.txt\t\ttrue\t\tMust be ignored\n"
                "[ ]\t\t\techo ok\t\tRun command\n");

    scaffold_project_dirs(proj, ledger_path);

    char path[1024];
    join_path(path, sizeof(path), proj, "src/core");
    CHECK(is_dir_present(path));
    join_path(path, sizeof(path), proj, "web/assets/css");
    CHECK(is_dir_present(path));

    char parent_escape[1024];
    snprintf(parent_escape, sizeof(parent_escape), "%s/../escape", proj);
    CHECK(!is_dir_present(parent_escape));
    CHECK(!is_dir_present("/tmp/abs_escape_dir"));

    /* Populate visible and ignored files */
    join_path(path, sizeof(path), proj, "src/core/engine.c");
    write_bytes(path, "int main(void) { return 0; }\n");
    join_path(path, sizeof(path), proj, ".git/config");
    write_bytes(path, "[core]\n");
    join_path(path, sizeof(path), proj, "logs/build.attempt1.log");
    write_bytes(path, "log\n");
    join_path(path, sizeof(path), proj, ".agemir_payload.txt");
    write_bytes(path, "payload\n");
    join_path(path, sizeof(path), proj, "node_modules/pkg/index.js");
    write_bytes(path, "module.exports = {};\n");
    join_path(path, sizeof(path), proj, "__pycache__/mod.pyc");
    write_bytes(path, "pyc\n");

    char tree[2048];
    list_project_files(proj, tree, sizeof(tree));

    CHECK(strstr(tree, "tasks.txt") != NULL);
    CHECK(strstr(tree, "src/core/engine.c") != NULL);
    CHECK(strstr(tree, ".git") == NULL);
    CHECK(strstr(tree, "logs/") == NULL);
    CHECK(strstr(tree, ".agemir_payload.txt") == NULL);
    CHECK(strstr(tree, "node_modules") == NULL);
    CHECK(strstr(tree, "__pycache__") == NULL);

    remove_tree(proj);
}

/* ============================================================================
 * Test 2: read_file_capped line-boundary truncation
 * ============================================================================ */
static void test_line_boundary_truncation(void) {
    char tmpl[] = "/tmp/agemir_builder_trunc_XXXXXX";
    char *dir = make_temp_dir(tmpl);

    char path[1024];
    join_path(path, sizeof(path), dir, "sample.txt");
    const char *content =
        "line-one-aaaa\n"   /* 14 bytes -> ends at 14 */
        "line-two-bbbb\n"   /* 14 bytes -> ends at 28 */
        "line-three-cc\n"   /* 14 bytes -> ends at 42 */
        "line-four-ddd\n";  /* 14 bytes -> ends at 56 */
    write_bytes(path, content);

    /* Cap of 35 should cut cleanly after line-two-bbbb\n (byte 28), omitting 28 bytes. */
    char *capped = read_file_capped(path, 35);
    CHECK(capped != NULL);
    CHECK(strncmp(capped, "line-one-aaaa\nline-two-bbbb\n", 28) == 0);
    CHECK(strstr(capped, "line-three") == NULL);

    char expected_marker[128];
    snprintf(expected_marker, sizeof(expected_marker),
             "[...truncated: %zu bytes omitted]\n", strlen(content) - 28u);
    CHECK(strstr(capped, expected_marker) != NULL);

    /* Full read when within cap. */
    char *full = read_file_capped(path, strlen(content));
    CHECK(full != NULL);
    CHECK(strcmp(full, content) == 0);

    free(capped);
    free(full);
    remove_tree(dir);
}

/* ============================================================================
 * Test 3: Warm retries, single unload, retry history, and attempt log bug fix
 * ============================================================================ */
typedef struct WarmRetryCtx {
    int chat_calls;
    int unload_calls;
    int unload_before_second_chat;
    int saw_previous_attempts_on_2;
    int saw_attempt1_error_on_2;
    int saw_keep_alive_warm;
    int saw_tree_in_prompt;
} WarmRetryCtx;

static int warm_retry_transport(const char *method, const char *url,
                                const char *const *headers, size_t header_count,
                                const char *body, long timeout_seconds,
                                long *out_http_status, char **out_body,
                                char *out_error, size_t error_size, void *ctx) {
    (void)method; (void)url; (void)headers; (void)header_count;
    (void)timeout_seconds; (void)out_error; (void)error_size;
    WarmRetryCtx *s = (WarmRetryCtx *)ctx;
    *out_http_status = 200;

    if (is_unload_body(body)) {
        s->unload_calls++;
        *out_body = provider_strdup("{\"done\":true}");
        return 0;
    }

    s->chat_calls++;
    cJSON *req = cJSON_Parse(body);
    CHECK(req != NULL);
    const cJSON *ka = cJSON_GetObjectItemCaseSensitive(req, "keep_alive");
    if (cJSON_IsString(ka) && strcmp(ka->valuestring, "5m") == 0) {
        s->saw_keep_alive_warm++;
    }
    cJSON_Delete(req);

    char *prompt = extract_user_prompt_from_body(body);
    CHECK(prompt != NULL);
    if (strstr(prompt, "### PROJECT FILES ###") != NULL &&
        strstr(prompt, "context.md") != NULL) {
        s->saw_tree_in_prompt++;
    }

    if (s->chat_calls == 1) {
        *out_body = make_ollama_reply_json("```\nbad output\n```\n");
    } else {
        s->unload_before_second_chat = s->unload_calls;
        if (strstr(prompt, "### PREVIOUS ATTEMPTS") != NULL) {
            s->saw_previous_attempts_on_2 = 1;
        }
        if (strstr(prompt, "MISSING_GOOD_TOKEN") != NULL) {
            s->saw_attempt1_error_on_2 = 1;
        }
        *out_body = make_ollama_reply_json("```\nGOOD_TOKEN\n```\n");
    }

    free(prompt);
    return 0;
}

static void test_warm_retries_and_single_unload(void) {
    char tmpl[] = "/tmp/agemir_builder_warm_XXXXXX";
    char *proj = make_temp_dir(tmpl);

    char path[1024];
    join_path(path, sizeof(path), proj, "context.md");
    write_bytes(path, "# Demo\n");
    join_path(path, sizeof(path), proj, "templates/ui_guidelines.md");
    write_bytes(path, "Minimal style.\n");
    join_path(path, sizeof(path), proj, "tasks.txt");
    write_bytes(path,
                "# Build\n"
                "[ ]\thello.txt\t\tgrep -q GOOD_TOKEN hello.txt || (echo MISSING_GOOD_TOKEN; exit 1)\t\tWrite hello\n");

    WarmRetryCtx ctx;
    memset(&ctx, 0, sizeof(ctx));
    provider_set_transport_hook(warm_retry_transport, &ctx);

    ProviderConfig cfg;
    provider_config_init(&cfg, PROVIDER_OLLAMA);
    snprintf(cfg.model, sizeof(cfg.model), "%s", "test-model");
    cfg.keep_alive_seconds = 0; /* run_agent_with_provider must warm retries to 300s */

    int ok = run_agent_with_provider(&cfg, proj);
    provider_set_transport_hook(NULL, NULL);

    CHECK(ok == 1);
    CHECK(ctx.chat_calls == 2);
    CHECK(ctx.unload_before_second_chat == 0);
    CHECK(ctx.unload_calls == 1);
    CHECK(ctx.saw_keep_alive_warm == 2);
    CHECK(ctx.saw_tree_in_prompt == 2);
    CHECK(ctx.saw_previous_attempts_on_2 == 1);
    CHECK(ctx.saw_attempt1_error_on_2 == 1);

    /* Attempt 1 log must record the actual verify feedback (not empty). */
    join_path(path, sizeof(path), proj, "logs/hello.txt.attempt1.log");
    char *log1 = read_file(path);
    CHECK(log1 != NULL);
    CHECK(strstr(log1, "MISSING_GOOD_TOKEN") != NULL);
    const char *fb_hdr = strstr(log1, "--- feedback given to the model ---");
    CHECK(fb_hdr != NULL);
    const char *out_hdr = strstr(fb_hdr, "--- model output ---");
    CHECK(out_hdr != NULL);
    const char *found_in_fb = strstr(fb_hdr, "MISSING_GOOD_TOKEN");
    CHECK(found_in_fb != NULL && found_in_fb < out_hdr);
    free(log1);

    /* Ledger must be marked done. */
    join_path(path, sizeof(path), proj, "tasks.txt");
    char *ledger = read_file(path);
    CHECK(ledger != NULL && strstr(ledger, "[x]") != NULL);
    free(ledger);

    remove_tree(proj);
}

/* ============================================================================
 * Test 4: Edit mode applies unique patch on attempt 2 for files > 2 KB
 * ============================================================================ */
typedef struct EditModeCtx {
    int chat_calls;
    int unload_calls;
    int saw_schema_on_2;
    int saw_no_schema_on_1;
} EditModeCtx;

static int edit_mode_transport(const char *method, const char *url,
                               const char *const *headers, size_t header_count,
                               const char *body, long timeout_seconds,
                               long *out_http_status, char **out_body,
                               char *out_error, size_t error_size, void *ctx) {
    (void)method; (void)url; (void)headers; (void)header_count;
    (void)timeout_seconds; (void)out_error; (void)error_size;
    EditModeCtx *s = (EditModeCtx *)ctx;
    *out_http_status = 200;

    if (is_unload_body(body)) {
        s->unload_calls++;
        *out_body = provider_strdup("{\"done\":true}");
        return 0;
    }

    s->chat_calls++;
    cJSON *req = cJSON_Parse(body);
    CHECK(req != NULL);
    const cJSON *fmt = cJSON_GetObjectItemCaseSensitive(req, "format");
    if (s->chat_calls == 1) {
        s->saw_no_schema_on_1 = (fmt == NULL);
        *out_body = make_ollama_reply_json("```\nstill OLD value\n```\n");
    } else {
        s->saw_schema_on_2 = cJSON_IsObject(fmt);
        *out_body = make_ollama_reply_json(
            "{\"mode\":\"edits\",\"edits\":[{\"find\":\"OLD_VALUE_MARKER\","
            "\"replace\":\"NEW_VALUE_MARKER\"}],\"content\":\"\"}");
    }
    cJSON_Delete(req);
    return 0;
}

static void test_edit_mode_applies_unique_patch_against_full_file(void) {
    char tmpl[] = "/tmp/agemir_builder_edit_XXXXXX";
    char *proj = make_temp_dir(tmpl);

    /* Build an existing file > EDIT_MODE_THRESHOLD_BYTES (2048). */
    size_t tail_len = 2500;
    char *orig = (char *)malloc(tail_len + 128);
    CHECK(orig != NULL);
    int head = snprintf(orig, 128, "header line\nOLD_VALUE_MARKER\n");
    CHECK(head > 0);
    size_t pos = (size_t)head;
    for (int i = 0; pos + 20 < tail_len; i++) {
        int w = snprintf(orig + pos, 20, "tail_%04d_keep_me\n", i);
        CHECK(w > 0);
        pos += (size_t)w;
    }
    pos += (size_t)snprintf(orig + pos, 32, "UNTOUCHED_TAIL_END\n");
    CHECK(pos > EDIT_MODE_THRESHOLD_BYTES);

    char target[1024], path[1024];
    join_path(target, sizeof(target), proj, "big.txt");
    write_bytes(target, orig);

    join_path(path, sizeof(path), proj, "context.md");
    write_bytes(path, "# Edit Mode\n");
    join_path(path, sizeof(path), proj, "tasks.txt");
    write_bytes(path,
                "# Edit\n"
                "[ ]\tbig.txt\t\tgrep -q NEW_VALUE_MARKER big.txt && grep -q UNTOUCHED_TAIL_END big.txt\t\tUpdate marker\n");

    EditModeCtx ctx;
    memset(&ctx, 0, sizeof(ctx));
    provider_set_transport_hook(edit_mode_transport, &ctx);

    ProviderConfig cfg;
    provider_config_init(&cfg, PROVIDER_OLLAMA);
    snprintf(cfg.model, sizeof(cfg.model), "%s", "test-model");

    int ok = run_agent_with_provider(&cfg, proj);
    provider_set_transport_hook(NULL, NULL);

    CHECK(ok == 1);
    CHECK(ctx.chat_calls == 2);
    CHECK(ctx.unload_calls == 1);
    CHECK(ctx.saw_no_schema_on_1 == 1);
    CHECK(ctx.saw_schema_on_2 == 1);

    char *updated = read_file(target);
    CHECK(updated != NULL);
    CHECK(strstr(updated, "NEW_VALUE_MARKER") != NULL);
    CHECK(strstr(updated, "OLD_VALUE_MARKER") == NULL);
    CHECK(strstr(updated, "UNTOUCHED_TAIL_END") != NULL);
    CHECK(strlen(updated) == strlen(orig));

    free(updated);
    free(orig);
    remove_tree(proj);
}

/* ============================================================================
 * Test 5: Ambiguous edit rejection and truncated-file safety invariant
 * ============================================================================ */
typedef struct TruncSafetyCtx {
    int chat_calls;
    int unload_calls;
    int saw_trunc_feedback_on_2;
    int saw_trunc_feedback_on_3;
} TruncSafetyCtx;

static int trunc_safety_transport(const char *method, const char *url,
                                  const char *const *headers, size_t header_count,
                                  const char *body, long timeout_seconds,
                                  long *out_http_status, char **out_body,
                                  char *out_error, size_t error_size, void *ctx) {
    (void)method; (void)url; (void)headers; (void)header_count;
    (void)timeout_seconds; (void)out_error; (void)error_size;
    TruncSafetyCtx *s = (TruncSafetyCtx *)ctx;
    *out_http_status = 200;

    if (is_unload_body(body)) {
        s->unload_calls++;
        *out_body = provider_strdup("{\"done\":true}");
        return 0;
    }

    s->chat_calls++;
    char *prompt = extract_user_prompt_from_body(body);
    CHECK(prompt != NULL);

    if (s->chat_calls == 1) {
        /* Try mode: "full" on truncated file -> MUST be rejected! */
        *out_body = make_ollama_reply_json(
            "{\"mode\":\"full\",\"edits\":[],\"content\":\"WIPED_FILE\"}");
    } else if (s->chat_calls == 2) {
        if (strstr(prompt, "Input file was truncated; return unique find/replace edits only") != NULL) {
            s->saw_trunc_feedback_on_2 = 1;
        }
        /* Try full-file fenced fallback on truncated file -> MUST be rejected! */
        *out_body = make_ollama_reply_json("```\nWIPED_VIA_FENCE\n```\n");
    } else {
        if (strstr(prompt, "Input file was truncated; return unique find/replace edits only") != NULL) {
            s->saw_trunc_feedback_on_3 = 1;
        }
        /* Valid unique edit against the full file -> MUST succeed preserving tail! */
        *out_body = make_ollama_reply_json(
            "{\"mode\":\"edits\",\"edits\":[{\"find\":\"UNIQUE_HEAD_OLD\","
            "\"replace\":\"UNIQUE_HEAD_NEW\"}],\"content\":\"\"}");
    }

    free(prompt);
    return 0;
}

static void test_edit_mode_ambiguous_and_truncated_file(void) {
    /* Part A: Unit check — duplicate find snippet rejected without mutating original. */
    const char *orig_dup = "alpha\nDUP_LINE\nbeta\nDUP_LINE\ngamma\n";
    char *updated = (char *)0x1;
    char err[256] = "";
    int rc = apply_structured_edits(
        orig_dup,
        "{\"mode\":\"edits\",\"edits\":[{\"find\":\"DUP_LINE\",\"replace\":\"NEW\"}],\"content\":\"\"}",
        &updated, 1, err, sizeof(err));
    CHECK(rc == 0);
    CHECK(updated == NULL);
    CHECK(err[0] != '\0');
    CHECK(strstr(orig_dup, "DUP_LINE") != NULL);

    /* Part B: Unit check — allow_full == 0 rejects mode: "full". */
    err[0] = '\0';
    rc = apply_structured_edits(
        orig_dup,
        "{\"mode\":\"full\",\"edits\":[],\"content\":\"REPLACED\"}",
        &updated, 0, err, sizeof(err));
    CHECK(rc == 0);
    CHECK(updated == NULL);
    CHECK(strstr(err, "truncated") != NULL);

    /* Part C: End-to-end — target file > LOCAL_MAX_FILE_BYTES (16384). */
    char tmpl[] = "/tmp/agemir_builder_truncsafe_XXXXXX";
    char *proj = make_temp_dir(tmpl);

    size_t target_cap = LOCAL_MAX_FILE_BYTES + 2048;
    char *big = (char *)malloc(target_cap + 128);
    CHECK(big != NULL);
    int head = snprintf(big, 128, "UNIQUE_HEAD_OLD\n");
    CHECK(head > 0);
    size_t pos = (size_t)head;
    for (int i = 0; pos + 32 < target_cap; i++) {
        int w = snprintf(big + pos, 32, "body_line_%05d_padding_text\n", i);
        CHECK(w > 0);
        pos += (size_t)w;
    }
    pos += (size_t)snprintf(big + pos, 32, "OMITTED_TAIL_SENTINEL\n");
    CHECK(pos > LOCAL_MAX_FILE_BYTES);

    char target[1024], path[1024];
    join_path(target, sizeof(target), proj, "huge.txt");
    write_bytes(target, big);
    join_path(path, sizeof(path), proj, "context.md");
    write_bytes(path, "# Trunc Safety\n");
    join_path(path, sizeof(path), proj, "tasks.txt");
    write_bytes(path,
                "# Safe Edit\n"
                "[ ]\thuge.txt\t\tgrep -q UNIQUE_HEAD_NEW huge.txt && grep -q OMITTED_TAIL_SENTINEL huge.txt\t\tPatch head safely\n");

    TruncSafetyCtx ctx;
    memset(&ctx, 0, sizeof(ctx));
    provider_set_transport_hook(trunc_safety_transport, &ctx);

    ProviderConfig cfg;
    provider_config_init(&cfg, PROVIDER_OLLAMA);
    snprintf(cfg.model, sizeof(cfg.model), "%s", "test-model");

    int ok = run_agent_with_provider(&cfg, proj);
    provider_set_transport_hook(NULL, NULL);

    CHECK(ok == 1);
    CHECK(ctx.chat_calls == 3);
    CHECK(ctx.unload_calls == 1);
    CHECK(ctx.saw_trunc_feedback_on_2 == 1);
    CHECK(ctx.saw_trunc_feedback_on_3 == 1);

    char *final_text = read_file(target);
    CHECK(final_text != NULL);
    CHECK(strstr(final_text, "UNIQUE_HEAD_NEW") != NULL);
    CHECK(strstr(final_text, "WIPED_FILE") == NULL);
    CHECK(strstr(final_text, "WIPED_VIA_FENCE") == NULL);
    CHECK(strstr(final_text, "OMITTED_TAIL_SENTINEL") != NULL);
    CHECK(strlen(final_text) == strlen(big));

    free(final_text);
    free(big);
    remove_tree(proj);
}

/* ============================================================================
 * Test 6: Fenced rejected edit-JSON must not overwrite target_path (allow_full == 1)
 * ============================================================================ */
typedef struct FencedEditRejectCtx {
    int chat_calls;
    const char *target_path;
    int file_unchanged_after_reject;
    int saw_ambiguous_feedback_on_3;
} FencedEditRejectCtx;

static int fenced_edit_reject_transport(const char *method, const char *url,
                                        const char *const *headers, size_t header_count,
                                        const char *body, long timeout_seconds,
                                        long *out_http_status, char **out_body,
                                        char *out_error, size_t error_size, void *ctx) {
    (void)method; (void)url; (void)headers; (void)header_count;
    (void)timeout_seconds; (void)out_error; (void)error_size;
    FencedEditRejectCtx *s = (FencedEditRejectCtx *)ctx;
    *out_http_status = 200;

    if (is_unload_body(body)) {
        *out_body = provider_strdup("{\"done\":true}");
        return 0;
    }

    s->chat_calls++;
    if (s->chat_calls == 1) {
        /* Force retry to enter edit mode (attempt >= 2, file > 2 KB, allow_full == 1). */
        *out_body = make_ollama_reply_json("no code fence here");
    } else if (s->chat_calls == 2) {
        /* Return a fenced ambiguous edit-JSON envelope -> MUST be rejected, NOT written! */
        *out_body = make_ollama_reply_json(
            "```json\n"
            "{\"mode\":\"edits\",\"edits\":[{\"find\":\"DUP_TOKEN\",\"replace\":\"BAD\"}],\"content\":\"\"}\n"
            "```\n");
    } else {
        char *cur = read_file(s->target_path);
        CHECK(cur != NULL);
        s->file_unchanged_after_reject =
            (strstr(cur, "UNIQUE_OLD") != NULL && strstr(cur, "\"mode\"") == NULL);
        free(cur);

        char *prompt = extract_user_prompt_from_body(body);
        CHECK(prompt != NULL);
        s->saw_ambiguous_feedback_on_3 = (strstr(prompt, "ambiguous") != NULL);
        free(prompt);

        *out_body = make_ollama_reply_json(
            "{\"mode\":\"edits\",\"edits\":[{\"find\":\"UNIQUE_OLD\","
            "\"replace\":\"UNIQUE_NEW\"}],\"content\":\"\"}");
    }
    return 0;
}

static void test_fenced_rejected_edit_json_does_not_overwrite_file(void) {
    char tmpl[] = "/tmp/agemir_builder_fenced_XXXXXX";
    char *proj = make_temp_dir(tmpl);

    size_t cap = 2400;
    char *orig = (char *)malloc(cap + 128);
    CHECK(orig != NULL);
    int head = snprintf(orig, 128, "DUP_TOKEN\nDUP_TOKEN\nUNIQUE_OLD\n");
    CHECK(head > 0);
    size_t pos = (size_t)head;
    for (int i = 0; pos + 20 < cap; i++) {
        int w = snprintf(orig + pos, 20, "keep_%04d_line_ok\n", i);
        CHECK(w > 0);
        pos += (size_t)w;
    }
    pos += (size_t)snprintf(orig + pos, 32, "TAIL_SAFE_MARKER\n");
    CHECK(pos > EDIT_MODE_THRESHOLD_BYTES && pos < LOCAL_MAX_FILE_BYTES);

    char target[1024], path[1024];
    join_path(target, sizeof(target), proj, "fenced.txt");
    write_bytes(target, orig);

    join_path(path, sizeof(path), proj, "context.md");
    write_bytes(path, "# Fenced Edit Reject\n");
    /* Intentionally NO verify command: if JSON envelope overwrites the file it would pass! */
    join_path(path, sizeof(path), proj, "tasks.txt");
    write_bytes(path,
                "# Edit\n"
                "[ ]\tfenced.txt\t\t\t\tPatch safely without verify\n");

    FencedEditRejectCtx ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.target_path = target;
    provider_set_transport_hook(fenced_edit_reject_transport, &ctx);

    ProviderConfig cfg;
    provider_config_init(&cfg, PROVIDER_OLLAMA);
    snprintf(cfg.model, sizeof(cfg.model), "%s", "test-model");

    int ok = run_agent_with_provider(&cfg, proj);
    provider_set_transport_hook(NULL, NULL);

    CHECK(ok == 1);
    CHECK(ctx.chat_calls == 3);
    CHECK(ctx.file_unchanged_after_reject == 1);
    CHECK(ctx.saw_ambiguous_feedback_on_3 == 1);

    char *final_text = read_file(target);
    CHECK(final_text != NULL);
    CHECK(strstr(final_text, "UNIQUE_NEW") != NULL);
    CHECK(strstr(final_text, "TAIL_SAFE_MARKER") != NULL);
    CHECK(strstr(final_text, "\"mode\"") == NULL);

    free(final_text);
    free(orig);
    remove_tree(proj);
}

/* ============================================================================
 * Test 7: Secret redaction resolves API key from env when cfg.api_key is empty
 * ============================================================================ */
static char *make_openai_reply_json(const char *content) {
    cJSON *root = cJSON_CreateObject();
    CHECK(root != NULL);
    cJSON *choices = cJSON_AddArrayToObject(root, "choices");
    CHECK(choices != NULL);
    cJSON *first = cJSON_CreateObject();
    CHECK(first != NULL);
    cJSON *msg = cJSON_AddObjectToObject(first, "message");
    CHECK(msg != NULL);
    cJSON_AddStringToObject(msg, "role", "assistant");
    cJSON_AddStringToObject(msg, "content", content);
    cJSON_AddItemToArray(choices, first);
    char *out = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    CHECK(out != NULL);
    return out;
}

typedef struct EnvSecretCtx {
    int calls;
    const char *secret;
    int prompt_leaked_secret;
    int prompt_had_redacted;
} EnvSecretCtx;

static int env_secret_transport(const char *method, const char *url,
                                const char *const *headers, size_t header_count,
                                const char *body, long timeout_seconds,
                                long *out_http_status, char **out_body,
                                char *out_error, size_t error_size, void *ctx) {
    (void)method; (void)url; (void)headers; (void)header_count;
    (void)timeout_seconds; (void)out_error; (void)error_size;
    EnvSecretCtx *s = (EnvSecretCtx *)ctx;
    *out_http_status = 200;
    s->calls++;

    if (s->calls == 1) {
        char reply[256];
        snprintf(reply, sizeof(reply), "```\nbad %s\n```\n", s->secret);
        *out_body = make_openai_reply_json(reply);
    } else {
        char *prompt = extract_user_prompt_from_body(body);
        CHECK(prompt != NULL);
        if (strstr(prompt, s->secret) != NULL) s->prompt_leaked_secret = 1;
        if (strstr(prompt, "[REDACTED]") != NULL) s->prompt_had_redacted = 1;
        free(prompt);
        *out_body = make_openai_reply_json("```\nCLEAN_OK\n```\n");
    }
    return 0;
}

static void test_env_api_key_redaction(void) {
    const char *secret = "sk-test-env-secret-987654321";
    const char *prev_openai = getenv("OPENAI_API_KEY");
    char saved_openai[256] = "";
    int had_openai = 0;
    if (prev_openai) {
        had_openai = 1;
        CHECK(strlen(prev_openai) < sizeof(saved_openai));
        strcpy(saved_openai, prev_openai);
    }
    CHECK(setenv("OPENAI_API_KEY", secret, 1) == 0);

    char tmpl[] = "/tmp/agemir_builder_secret_XXXXXX";
    char *proj = make_temp_dir(tmpl);

    char path[1024];
    join_path(path, sizeof(path), proj, "context.md");
    write_bytes(path, "# Secret Redaction\n");
    join_path(path, sizeof(path), proj, "tasks.txt");
    write_bytes(path,
                "# Build\n"
                "[ ]\tsecret.txt\t\tgrep -q CLEAN_OK secret.txt || (echo leaked \"$OPENAI_API_KEY\"; exit 1)\t\tWrite clean file\n");

    EnvSecretCtx ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.secret = secret;
    provider_set_transport_hook(env_secret_transport, &ctx);

    ProviderConfig cfg;
    provider_config_init(&cfg, PROVIDER_OPENAI);
    /* Leave cfg.api_key empty so provider_resolve_api_key() resolves OPENAI_API_KEY. */
    CHECK(cfg.api_key[0] == '\0');

    int ok = run_agent_with_provider(&cfg, proj);
    provider_set_transport_hook(NULL, NULL);

    if (had_openai) {
        CHECK(setenv("OPENAI_API_KEY", saved_openai, 1) == 0);
    } else {
        CHECK(unsetenv("OPENAI_API_KEY") == 0);
    }

    CHECK(ok == 1);
    CHECK(ctx.calls == 2);
    CHECK(ctx.prompt_leaked_secret == 0);
    CHECK(ctx.prompt_had_redacted == 1);

    join_path(path, sizeof(path), proj, "logs/secret.txt.attempt1.log");
    char *log1 = read_file(path);
    CHECK(log1 != NULL);
    CHECK(strstr(log1, secret) == NULL);
    CHECK(strstr(log1, "[REDACTED]") != NULL);
    free(log1);

    join_path(path, sizeof(path), proj, "logs/secret.txt.attempt2.log");
    char *log2 = read_file(path);
    CHECK(log2 != NULL);
    CHECK(strstr(log2, secret) == NULL);
    CHECK(strstr(log2, "[REDACTED]") != NULL);
    free(log2);

    remove_tree(proj);
}

int main(void) {
    test_scaffold_and_project_file_tree();
    test_line_boundary_truncation();
    test_warm_retries_and_single_unload();
    test_edit_mode_applies_unique_patch_against_full_file();
    test_edit_mode_ambiguous_and_truncated_file();
    test_fenced_rejected_edit_json_does_not_overwrite_file();
    test_env_api_key_redaction();
    puts("test-layered-builder: all passed");
    return 0;
}
