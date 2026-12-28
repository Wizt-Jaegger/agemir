#ifndef AGENT_H
#define AGENT_H

#include "project.h"
#include "provider.h"
#include "planner_schemas.h"

#if !defined(_WIN32)
#include <dirent.h>
#endif

#define MAX_ATTEMPTS 5
#define MAX_INCLUDED_BYTES 4000
#define LOCAL_MAX_FILE_BYTES 16384
#define ONLINE_MAX_FILE_BYTES 65536
#define EDIT_MODE_THRESHOLD_BYTES 2048
#define MAX_RETRY_HISTORY 4
#define MAX_RETRY_HISTORY_BYTES 1200
#define MAX_PROJECT_TREE_BYTES 2000
#define MAX_PROJECT_TREE_DEPTH 4
#define PAYLOAD_NAME ".agemir_payload.txt"
#define STDERR_NAME ".agemir_stderr.txt"
#define VERIFY_OUTPUT_NAME ".agemir_verify.txt"
#define STATE_NAME "progress_state.txt"
#define PAUSE_NAME "PAUSE"
#define LOG_DIR_NAME "logs"
#define GENERATOR_TARGET "__template__"

typedef enum {
    TASK_DONE,
    TASK_FAILED,
    TASK_PAUSED,
    TASK_ERROR
} TaskResult;

typedef struct AgentProgress {
    char phase[32];
    char task[512];
    char file[256];
    char command[512];
    char reason[200];
    int total_tasks;
    int completed_tasks;
    int retry_attempt;
    int pause_requested;
    int paused;
    int complete;
    int failed;
} AgentProgress;

typedef void (*AgentProgressListener)(const AgentProgress* progress, void* context);
static AgentProgressListener agent_progress_listener = NULL;
static void* agent_progress_context = NULL;

void agent_report(const char* phase, int total, int completed, const Task* task,
                  int retry_attempt, int pause, int complete, int failed,
                  const char* reason) {
    if (!agent_progress_listener) return;
    AgentProgress progress;
    memset(&progress, 0, sizeof(progress));
    snprintf(progress.phase, sizeof(progress.phase), "%s", phase ? phase : "");
    if (task) {
        snprintf(progress.task, sizeof(progress.task), "%s", task->description);
        if (task->is_command) snprintf(progress.command, sizeof(progress.command), "%s", task->verify);
        else snprintf(progress.file, sizeof(progress.file), "%s", task->file);
    }
    snprintf(progress.reason, sizeof(progress.reason), "%s", reason ? reason : "");
    progress.total_tasks = total;
    progress.completed_tasks = completed;
    progress.retry_attempt = retry_attempt;
    progress.pause_requested = pause;
    progress.paused = pause;
    progress.complete = complete;
    progress.failed = failed;
    agent_progress_listener(&progress, agent_progress_context);
}

// Set by Ctrl+C while the agent runs. The agent finishes the current step and pauses.
static volatile sig_atomic_t pause_requested = 0;

void handle_interrupt(int signal_number) {
    (void)signal_number;
    pause_requested = 1;
}

// ==========================================
//      Ollama Control
// ==========================================
int ollama_installed(void) {
#if defined(_WIN32)
    // WinGet updates the user PATH, but the running Agemir process still has its old PATH.
    if (system("where.exe ollama.exe" DEV_NULL) == 0) return 1;
    const char* local = getenv("LOCALAPPDATA");
    if (!local) return 0;

    char directory[1024], executable[1100];
    int length = snprintf(directory, sizeof(directory), "%s\\Programs\\Ollama", local);
    if (length < 0 || (size_t)length >= sizeof(directory)) return 0;
    snprintf(executable, sizeof(executable), "%s\\ollama.exe", directory);
    if (!file_exists(executable)) return 0;

    const char* old_path = getenv("PATH");
    if (!old_path) old_path = "";
    size_t size = strlen(directory) + strlen(old_path) + 2;
    char* updated_path = malloc(size);
    if (!updated_path) return 0;
    snprintf(updated_path, size, "%s;%s", directory, old_path);
    int ok = _putenv_s("PATH", updated_path) == 0;
    free(updated_path);
    return ok;
#else
    return system("command -v ollama" DEV_NULL) == 0;
#endif
}

int ollama_server_ready(void) {
    return system("ollama list" DEV_NULL) == 0;
}

// Installs Ollama (after asking) and starts its server when needed.
int ensure_ollama_ready(void) {
#if OLLAMA_ENABLED
    if (!ollama_installed()) {
        if (!ask_yes_no(ui_strings[47])) {
            printf("%s %s\n", ui_strings[33], INSTALL_OLLAMA);
            return 0;
        }
        printf("%s\n", ui_strings[48]);
        {
            int status = system(INSTALL_OLLAMA);
            (void)status;
        }
        if (!ollama_installed()) {
            printf("%s %s\n", ui_strings[33], INSTALL_OLLAMA);
            return 0;
        }
    }

    if (!ollama_server_ready()) {
        printf("%s\n", ui_strings[49]);
        int status = system(START_OLLAMA_SERVER);
        (void)status;
        for (int i = 0; i < 20 && !ollama_server_ready(); i++) {
            sleep_seconds(1);
        }
        if (!ollama_server_ready()) {
            printf("%s\n", ui_strings[50]);
            return 0;
        }
    }
#endif
    return 1;
}

// Downloads the model when it is missing. The download progress is shown on screen.
int ensure_model(const char* model) {
#if OLLAMA_ENABLED
    char command[512];
    snprintf(command, sizeof(command), "ollama pull %s", model);
    if (system(command) != 0) {
        printf("%s could not download %s\n", ui_strings[55], model);
        return 0;
    }
#else
    (void)model;
#endif
    return 1;
}

// Frees the RAM held by the model so the next step starts from a clean machine.
void unload_model(const char* model) {
#if OLLAMA_ENABLED
    char command[512];
    snprintf(command, sizeof(command), "ollama stop %s %s", model, DEV_NULL);
    int status = system(command);
    (void)status;
#else
    (void)model;
#endif
}

// Returns what the model printed on stdout. Anything it printed on stderr goes to stderr_path.
char* run_model(const char* model, const char* payload_path, const char* stderr_path, const char* target_file) {
#if OLLAMA_ENABLED
    (void)target_file;

    char command[4608];
    snprintf(command, sizeof(command), "ollama run %s --nowordwrap < \"%s\" 2> \"%s\"",
             model, payload_path, stderr_path);
    FILE *pipe = POPEN(command, "r");
    if (!pipe) return NULL;

    size_t length = 0;
    size_t capacity = 4096;
    char* output = malloc(capacity);
    char chunk[1024];
    size_t received;

    while (output && (received = fread(chunk, 1, sizeof(chunk), pipe)) > 0) {
        while (length + received + 1 > capacity) capacity *= 2;
        char* grown = realloc(output, capacity);
        if (!grown) {
            free(output);
            output = NULL;
            break;
        }
        output = grown;
        memcpy(output + length, chunk, received);
        length += received;
    }
    if (output) output[length] = '\0';

    int failed = ferror(pipe);
    if (PCLOSE(pipe) != 0 || failed) {
        free(output);
        return NULL;
    }
    return output;
#else
    (void)model;
    (void)payload_path;
    remove(stderr_path);

    if (strcmp(target_file, GENERATOR_TARGET) == 0) {
        char* example = read_file(EXAMPLE_TEMPLATE_PATH);
        size_t size = (example ? strlen(example) : 0) + 64;
        char* output = malloc(size);
        if (output) snprintf(output, size, "```\n%s\n```\n", example ? example : "");
        free(example);
        return output;
    }

    char* output = malloc(strlen(target_file) + 64);
    if (output) snprintf(output, strlen(target_file) + 64, "```\nSimulated output for %s\n```\n", target_file);
    return output;
#endif
}

// The first "Error: ..." line Ollama printed, if any. Retrying cannot fix those.
int first_error_line(const char* errors, char* line, size_t size) {
    if (!errors) return 0;

    const char* match = strstr(errors, "Error:");
    if (!match) match = strstr(errors, "error:");
    if (!match) return 0;

    size_t length = strcspn(match, "\r\n");
    if (length >= size) length = size - 1;
    memcpy(line, match, length);
    line[length] = '\0';
    return 1;
}

// ==========================================
//      Project Tree & Scaffolding
// ==========================================
static int agent_should_skip_entry(const char* name) {
    if (!name || name[0] == '\0') return 1;
    if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0) return 1;
    if (strcmp(name, ".git") == 0 ||
        strcmp(name, LOG_DIR_NAME) == 0 ||
        strcmp(name, "node_modules") == 0 ||
        strcmp(name, "__pycache__") == 0) {
        return 1;
    }
    if (strncmp(name, ".agemir_", 8) == 0) return 1;
    return 0;
}

static int agent_cmp_cstr_ptr(const void* a, const void* b) {
    const char* sa = *(const char* const*)a;
    const char* sb = *(const char* const*)b;
    return strcmp(sa, sb);
}

static int agent_append_tree_line(char* out, size_t size, size_t* pos, const char* rel_path) {
    size_t len = strlen(rel_path);
    if (*pos + len + 2 > size) return 0;
    memcpy(out + *pos, rel_path, len);
    *pos += len;
    out[(*pos)++] = '\n';
    out[*pos] = '\0';
    return 1;
}

static void agent_list_files_rec(const char* root, const char* rel_dir, int depth,
                                 char* out, size_t size, size_t* pos, int* truncated) {
    if (*truncated) return;

    char full_dir[1024];
    if (rel_dir[0] == '\0') {
        int n = snprintf(full_dir, sizeof(full_dir), "%s", root);
        if (n < 0 || (size_t)n >= sizeof(full_dir)) return;
    } else {
        int n = snprintf(full_dir, sizeof(full_dir), "%s/%s", root, rel_dir);
        if (n < 0 || (size_t)n >= sizeof(full_dir)) return;
    }

    char** names = NULL;
    size_t count = 0;
    size_t cap = 0;

#if defined(_WIN32)
    char pattern[1056];
    int pn = snprintf(pattern, sizeof(pattern), "%s/*", full_dir);
    if (pn < 0 || (size_t)pn >= sizeof(pattern)) return;

    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE) return;

    do {
        if (agent_should_skip_entry(fd.cFileName)) continue;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) continue;
        if (count == cap) {
            size_t new_cap = cap ? cap * 2 : 16;
            char** grown = (char**)realloc(names, new_cap * sizeof(char*));
            if (!grown) break;
            names = grown;
            cap = new_cap;
        }
        char* copy = provider_strdup(fd.cFileName);
        if (!copy) break;
        names[count++] = copy;
    } while (FindNextFileA(h, &fd));
    FindClose(h);
#else
    DIR* dp = opendir(full_dir);
    if (!dp) return;

    struct dirent* ent;
    while ((ent = readdir(dp)) != NULL) {
        if (agent_should_skip_entry(ent->d_name)) continue;
        if (count == cap) {
            size_t new_cap = cap ? cap * 2 : 16;
            char** grown = (char**)realloc(names, new_cap * sizeof(char*));
            if (!grown) break;
            names = grown;
            cap = new_cap;
        }
        char* copy = provider_strdup(ent->d_name);
        if (!copy) break;
        names[count++] = copy;
    }
    closedir(dp);
#endif

    if (count > 1) {
        qsort(names, count, sizeof(char*), agent_cmp_cstr_ptr);
    }

    for (size_t i = 0; i < count && !*truncated; i++) {
        char rel_path[1024];
        int rn;
        if (rel_dir[0] == '\0') {
            rn = snprintf(rel_path, sizeof(rel_path), "%s", names[i]);
        } else {
            rn = snprintf(rel_path, sizeof(rel_path), "%s/%s", rel_dir, names[i]);
        }
        if (rn < 0 || (size_t)rn >= sizeof(rel_path)) continue;

        char full_path[2048];
        int fn = snprintf(full_path, sizeof(full_path), "%s/%s", root, rel_path);
        if (fn < 0 || (size_t)fn >= sizeof(full_path)) continue;

#if defined(_WIN32)
        DWORD attrs = GetFileAttributesA(full_path);
        if (attrs == INVALID_FILE_ATTRIBUTES || (attrs & FILE_ATTRIBUTE_REPARSE_POINT)) continue;
        if (attrs & FILE_ATTRIBUTE_DIRECTORY) {
            if (depth < MAX_PROJECT_TREE_DEPTH) {
                agent_list_files_rec(root, rel_path, depth + 1, out, size, pos, truncated);
            }
        } else {
            if (!agent_append_tree_line(out, size, pos, rel_path)) {
                *truncated = 1;
            }
        }
#else
        struct stat st;
        if (lstat(full_path, &st) != 0) continue;
        if (S_ISLNK(st.st_mode)) continue;
        if (S_ISDIR(st.st_mode)) {
            if (depth < MAX_PROJECT_TREE_DEPTH) {
                agent_list_files_rec(root, rel_path, depth + 1, out, size, pos, truncated);
            }
        } else if (S_ISREG(st.st_mode)) {
            if (!agent_append_tree_line(out, size, pos, rel_path)) {
                *truncated = 1;
            }
        }
#endif
    }

    for (size_t i = 0; i < count; i++) free(names[i]);
    free(names);
}

void list_project_files(const char* project_path, char* out, size_t size) {
    if (!out || size == 0) return;
    out[0] = '\0';
    if (!project_path || !project_path[0]) return;

    size_t pos = 0;
    int truncated = 0;
    agent_list_files_rec(project_path, "", 0, out, size, &pos, &truncated);
}

void scaffold_project_dirs(const char* project_path, const char* ledger_path) {
    if (!project_path || !project_path[0] || !ledger_path || !ledger_path[0]) return;

    FILE* f = fopen(ledger_path, "rb");
    if (!f) return;

    char line[4096];
    while (fgets(line, sizeof(line), f)) {
        line[strcspn(line, "\r\n")] = '\0';
        if (strncmp(line, "[ ]", 3) != 0) continue;

        Task task;
        memset(&task, 0, sizeof(task));
        if (!parse_ledger_line(line, &task)) continue;
        if (task.is_command || !is_safe_relative_path(task.file)) continue;

        char full_path[1536];
        int n = snprintf(full_path, sizeof(full_path), "%s/%s", project_path, task.file);
        if (n > 0 && (size_t)n < sizeof(full_path)) {
            make_parent_dirs(full_path);
        }
    }
    fclose(f);
}

// ==========================================
//      Rolling Retry Memory
// ==========================================
typedef struct RetryHistory {
    char entries[MAX_RETRY_HISTORY][300];
    int count;
} RetryHistory;

static void retry_history_append(RetryHistory* hist, int attempt, const char* summary) {
    if (!hist || !summary || summary[0] == '\0') return;

    char compact[260];
    size_t slen = strlen(summary);
    const char* src = summary;
    if (slen > sizeof(compact) - 1) {
        src = summary + (slen - (sizeof(compact) - 1));
    }

    size_t j = 0;
    int last_space = 0;
    for (size_t i = 0; src[i] != '\0' && j + 1 < sizeof(compact); i++) {
        unsigned char c = (unsigned char)src[i];
        if (c == '\r' || c == '\n' || c == '\t') c = ' ';
        if (c == ' ') {
            if (j == 0 || last_space) continue;
            last_space = 1;
        } else {
            last_space = 0;
        }
        compact[j++] = (char)c;
    }
    while (j > 0 && compact[j - 1] == ' ') j--;
    compact[j] = '\0';

    if (hist->count == MAX_RETRY_HISTORY) {
        for (int i = 1; i < MAX_RETRY_HISTORY; i++) {
            memcpy(hist->entries[i - 1], hist->entries[i], sizeof(hist->entries[0]));
        }
        hist->count--;
    }

    snprintf(hist->entries[hist->count], sizeof(hist->entries[0]),
             "- Attempt %d: %s", attempt, compact);
    hist->count++;
}

static void retry_history_format(const RetryHistory* hist, char* out, size_t out_size) {
    if (!out || out_size == 0) return;
    out[0] = '\0';
    if (!hist || hist->count <= 0) return;

    size_t budget = out_size - 1;
    if (budget > MAX_RETRY_HISTORY_BYTES) budget = MAX_RETRY_HISTORY_BYTES;

    int start = hist->count;
    size_t total = 0;
    for (int i = hist->count - 1; i >= 0; i--) {
        size_t need = strlen(hist->entries[i]) + 1;
        if (total + need > budget && start < hist->count) break;
        if (total + need > budget) {
            /* Ensure at least the newest entry is shown, clipped cleanly. */
            size_t clip = budget > 0 ? budget - 1 : 0;
            size_t elen = strlen(hist->entries[i]);
            if (elen < clip) clip = elen;
            if (clip > 0) memcpy(out, hist->entries[i], clip);
            if (budget > 0) out[clip++] = '\n';
            out[clip] = '\0';
            return;
        }
        total += need;
        start = i;
    }

    size_t pos = 0;
    for (int i = start; i < hist->count; i++) {
        size_t elen = strlen(hist->entries[i]);
        if (pos + elen + 1 > budget) break;
        memcpy(out + pos, hist->entries[i], elen);
        pos += elen;
        out[pos++] = '\n';
        out[pos] = '\0';
    }
}

// ==========================================
//      Payload
// ==========================================
char* read_file_capped(const char* path, size_t max_bytes) {
    char* text = read_file(path);
    if (!text) return NULL;
    size_t total_len = strlen(text);
    if (total_len <= max_bytes) return text;

    size_t cut_pos = 0;
    int found_nl = 0;
    for (size_t i = max_bytes; i > 0; i--) {
        if (text[i - 1] == '\n') {
            cut_pos = i;
            found_nl = 1;
            break;
        }
    }
    if (!found_nl) {
        cut_pos = max_bytes;
    }

    size_t omitted = total_len - cut_pos;
    char marker[96];
    int mlen = snprintf(marker, sizeof(marker), "%s[...truncated: %zu bytes omitted]\n",
                        found_nl ? "" : "\n", omitted);
    if (mlen < 0) mlen = 0;

    char* capped = (char*)malloc(cut_pos + (size_t)mlen + 1);
    if (capped) {
        if (cut_pos > 0) memcpy(capped, text, cut_pos);
        if (mlen > 0) memcpy(capped + cut_pos, marker, (size_t)mlen);
        capped[cut_pos + (size_t)mlen] = '\0';
    }
    free(text);
    return capped;
}

static void write_reads_capped(FILE* payload, const char* project_path,
                               const char* reads, size_t max_file_bytes) {
    char list[512];
    snprintf(list, sizeof(list), "%s", reads);

    for (char* name = strtok(list, ","); name; name = strtok(NULL, ",")) {
        name = trim(name);
        char path[1024];
        join_path(path, sizeof(path), project_path, name);

        char* text = read_file_capped(path, max_file_bytes);
        if (text) fprintf(payload, "### FILE %s ###\n%s\n\n", name, text);
        free(text);
    }
}

void write_reads(FILE* payload, const char* project_path, const char* reads) {
    write_reads_capped(payload, project_path, reads, MAX_INCLUDED_BYTES);
}

// UI templates and icon/image links, only for tasks that ask for them with UI.
static void write_ui_templates_capped(FILE* payload, const char* project_path,
                                      const char* ui, size_t max_file_bytes) {
    if (ui[0] == '\0') return;

    char list[256];
    snprintf(list, sizeof(list), "%s", ui);
    for (char* name = strtok(list, ","); name; name = strtok(NULL, ",")) {
        name = trim(name);
        char relative[512], path[1024];
        snprintf(relative, sizeof(relative), "templates/ui/%s", name);
        join_path(path, sizeof(path), project_path, relative);

        char* text = read_file_capped(path, max_file_bytes);
        if (text) fprintf(payload, "### UI TEMPLATE %s (follow this design) ###\n%s\n\n", name, text);
        free(text);
    }

    char links_path[1024];
    join_path(links_path, sizeof(links_path), project_path, "templates/asset_links.txt");
    size_t links_cap = max_file_bytes < 1500 ? max_file_bytes : 1500;
    char* links = read_file_capped(links_path, links_cap);
    if (links) fprintf(payload, "### ASSET LINKS (use only these for icons and images) ###\n%s\n\n", links);
    free(links);
}

void write_ui_templates(FILE* payload, const char* project_path, const char* ui) {
    write_ui_templates_capped(payload, project_path, ui, MAX_INCLUDED_BYTES);
}

static char* agent_dup_redacted(const char* text, const char* secret);

static int write_payload_ext(const char* project_path, const Task* task, const char* feedback,
                             size_t max_file_bytes, const RetryHistory* history,
                             int use_edit_mode, int allow_full, int include_system_prefix,
                             const char* api_key) {
    char payload_path[1024], context_path[1024], style_path[1024], target_path[1024], ledger_path[1024];
    join_path(payload_path, sizeof(payload_path), project_path, PAYLOAD_NAME);
    join_path(context_path, sizeof(context_path), project_path, "context.md");
    join_path(style_path, sizeof(style_path), project_path, "templates/ui_guidelines.md");
    join_path(target_path, sizeof(target_path), project_path, task->file);
    join_path(ledger_path, sizeof(ledger_path), project_path, "tasks.txt");

    FILE* payload = fopen(payload_path, "w");
    if (!payload) return 0;

    char* context_text = read_file_capped(context_path, max_file_bytes);
    char* style_text = read_file_capped(style_path, max_file_bytes);
    char* current_text = read_file_capped(target_path, max_file_bytes);

    char tree[MAX_PROJECT_TREE_BYTES + 1];
    list_project_files(project_path, tree, sizeof(tree));

    if (include_system_prefix) {
        fprintf(payload,
                "SYSTEM: You are a coding agent completing one task of a larger project.\n"
                "Reply with ONLY the complete final content of the file `%s` inside a single fenced code block.\n"
                "Do not explain anything and do not write any other file.\n\n",
                task->file);
    }

    fprintf(payload, "### PROJECT CONTEXT ###\n%s\n\n", context_text ? context_text : "");
    fprintf(payload, "### STYLE GUIDELINES ###\n%s\n\n", style_text ? style_text : "");
    fprintf(payload, "### PROJECT FILES ###\n%s\n", tree[0] ? tree : "(none)\n");
    fprintf(payload, "### VERIFIED FILES ###\n");
    ledger_write_built_summary(payload, ledger_path, task->reads);
    fprintf(payload, "\n### CURRENT GOAL ###\n%s\n\n", task->goal);
    write_reads_capped(payload, project_path, task->reads, max_file_bytes);
    write_ui_templates_capped(payload, project_path, task->ui, max_file_bytes);
    fprintf(payload, "### CURRENT CONTENT OF %s ###\n", task->file);
    if (current_text) {
        if (api_key && strlen(api_key) >= 4) {
            char* safe_current = agent_dup_redacted(current_text, api_key);
            fprintf(payload, "%s\n\n", safe_current ? safe_current : "");
            free(safe_current);
        } else {
            fprintf(payload, "%s\n\n", current_text);
        }
    } else {
        fprintf(payload, "(new file)\n\n");
    }
    fprintf(payload, "### TASK ###\n%s\n", task->description);
    if (task->verify[0]) fprintf(payload, "Acceptance check: %s\n", task->verify);

    if (history && history->count > 0) {
        char hist_buf[MAX_RETRY_HISTORY_BYTES + 1];
        retry_history_format(history, hist_buf, sizeof(hist_buf));
        if (hist_buf[0] != '\0') {
            provider_redact_secret_buf(hist_buf, sizeof(hist_buf), api_key);
            fprintf(payload, "\n### PREVIOUS ATTEMPTS (avoid repeating these mistakes) ###\n%s", hist_buf);
        }
    }

    if (feedback && feedback[0] != '\0') {
        char safe_fb[2048];
        provider_copy_redacted_snippet(feedback, safe_fb, sizeof(safe_fb), api_key);
        fprintf(payload, "\n### PREVIOUS ATTEMPT FAILED ###\n%s\n", safe_fb);
    }

    if (use_edit_mode) {
        if (allow_full) {
            fprintf(payload,
                    "\nREMINDER: reply with JSON matching the edit_or_full schema for `%s` "
                    "(mode=\"edits\" with unique find/replace snippets, or mode=\"full\").\n",
                    task->file);
        } else {
            fprintf(payload,
                    "\nREMINDER: `%s` was truncated above. Reply ONLY with JSON mode=\"edits\" "
                    "containing unique find/replace snippets and content=\"\". mode=\"full\" is forbidden.\n",
                    task->file);
        }
    } else {
        fprintf(payload, "\nREMINDER: reply with ONLY the complete content of `%s` in one fenced code block.\n", task->file);
    }

    free(context_text);
    free(style_text);
    free(current_text);
    fclose(payload);
    return 1;
}

int write_payload(const char* project_path, const Task* task, const char* feedback) {
    return write_payload_ext(project_path, task, feedback, MAX_INCLUDED_BYTES, NULL, 0, 1, 1, NULL);
}

// ==========================================
//      Applying & Verifying Output
// ==========================================
// Returns the content of the outermost fenced code block, or NULL if the
// reply has no complete, non-empty block.
char* extract_code_block(const char* text) {
    const char* open_fence = strstr(text, "```");
    if (!open_fence) return NULL;

    const char* body = strchr(open_fence, '\n');
    if (!body) return NULL;
    body++;

    const char* close_fence = NULL;
    for (const char* p = strstr(body, "\n```"); p; p = strstr(p + 1, "\n```")) {
        close_fence = p;
    }
    if (!close_fence) return NULL;

    size_t length = (size_t)(close_fence - body) + 1;
    char* code = malloc(length + 1);
    if (!code) return NULL;
    memcpy(code, body, length);
    code[length] = '\0';

    const char* check = code;
    while (isspace((unsigned char)*check)) check++;
    if (*check == '\0') {
        free(code);
        return NULL;
    }
    return code;
}

// Applies a structured edit_or_full JSON reply without mutating original.
// Returns 1 on success (setting *out_updated), 0 on error (setting err).
int apply_structured_edits(const char* original, const char* json_reply,
                           char** out_updated, int allow_full,
                           char* err, size_t err_size) {
    if (err && err_size > 0) err[0] = '\0';
    if (out_updated) *out_updated = NULL;

    if (!original || !json_reply || !out_updated) {
        if (err && err_size > 0) {
            snprintf(err, err_size, "invalid arguments to apply_structured_edits");
        }
        return 0;
    }

    cJSON* root = cJSON_Parse(json_reply);
    if (!root) {
        char* inner = extract_code_block(json_reply);
        if (inner) {
            root = cJSON_Parse(inner);
            free(inner);
        }
    }
    if (!root || !cJSON_IsObject(root)) {
        cJSON_Delete(root);
        if (err && err_size > 0) {
            snprintf(err, err_size, "reply is not a valid JSON object");
        }
        return 0;
    }

    const cJSON* mode_item = cJSON_GetObjectItemCaseSensitive(root, "mode");
    if (!cJSON_IsString(mode_item) || !mode_item->valuestring) {
        cJSON_Delete(root);
        if (err && err_size > 0) {
            snprintf(err, err_size, "mode must be \"edits\" or \"full\"");
        }
        return 0;
    }

    if (strcmp(mode_item->valuestring, "full") == 0) {
        if (!allow_full) {
            cJSON_Delete(root);
            if (err && err_size > 0) {
                snprintf(err, err_size,
                         "Input file was truncated; return unique find/replace edits only");
            }
            return 0;
        }
        const cJSON* content = cJSON_GetObjectItemCaseSensitive(root, "content");
        if (!cJSON_IsString(content) || !content->valuestring) {
            cJSON_Delete(root);
            if (err && err_size > 0) {
                snprintf(err, err_size, "mode \"full\" requires a string content field");
            }
            return 0;
        }
        char* copy = provider_strdup(content->valuestring);
        cJSON_Delete(root);
        if (!copy) {
            if (err && err_size > 0) snprintf(err, err_size, "out of memory");
            return 0;
        }
        *out_updated = copy;
        return 1;
    }

    if (strcmp(mode_item->valuestring, "edits") != 0) {
        cJSON_Delete(root);
        if (err && err_size > 0) {
            snprintf(err, err_size, "mode must be \"edits\" or \"full\"");
        }
        return 0;
    }

    const cJSON* edits = cJSON_GetObjectItemCaseSensitive(root, "edits");
    if (!cJSON_IsArray(edits) || cJSON_GetArraySize(edits) == 0) {
        cJSON_Delete(root);
        if (err && err_size > 0) {
            snprintf(err, err_size, "mode \"edits\" requires a non-empty edits array");
        }
        return 0;
    }

    char* working = provider_strdup(original);
    if (!working) {
        cJSON_Delete(root);
        if (err && err_size > 0) snprintf(err, err_size, "out of memory");
        return 0;
    }

    int edit_idx = 0;
    const cJSON* item = NULL;
    cJSON_ArrayForEach(item, edits) {
        edit_idx++;
        if (!cJSON_IsObject(item)) {
            if (err && err_size > 0) {
                snprintf(err, err_size, "edit %d must be an object with find and replace", edit_idx);
            }
            free(working);
            cJSON_Delete(root);
            return 0;
        }

        const cJSON* find_item = cJSON_GetObjectItemCaseSensitive(item, "find");
        const cJSON* rep_item = cJSON_GetObjectItemCaseSensitive(item, "replace");
        if (!cJSON_IsString(find_item) || !find_item->valuestring || find_item->valuestring[0] == '\0' ||
            !cJSON_IsString(rep_item) || !rep_item->valuestring) {
            if (err && err_size > 0) {
                snprintf(err, err_size,
                         "edit %d requires a non-empty string find and string replace", edit_idx);
            }
            free(working);
            cJSON_Delete(root);
            return 0;
        }

        const char* find_str = find_item->valuestring;
        const char* rep_str = rep_item->valuestring;
        size_t find_len = strlen(find_str);
        size_t rep_len = strlen(rep_str);

        size_t matches = 0;
        const char* first_match = NULL;
        const char* scan = working;
        while ((scan = strstr(scan, find_str)) != NULL) {
            if (!first_match) first_match = scan;
            matches++;
            if (matches > 1) break;
            scan++;
        }

        if (matches == 0) {
            if (err && err_size > 0) {
                snprintf(err, err_size, "edit %d: find snippet was not found in the file", edit_idx);
            }
            free(working);
            cJSON_Delete(root);
            return 0;
        }
        if (matches > 1) {
            if (err && err_size > 0) {
                snprintf(err, err_size,
                         "edit %d: find snippet is ambiguous (multiple matches); include more context",
                         edit_idx);
            }
            free(working);
            cJSON_Delete(root);
            return 0;
        }

        size_t work_len = strlen(working);
        size_t prefix_len = (size_t)(first_match - working);
        size_t base_len = work_len - find_len;
        if (rep_len > ((size_t)-1) - base_len - 1) {
            if (err && err_size > 0) snprintf(err, err_size, "edit %d: result too large", edit_idx);
            free(working);
            cJSON_Delete(root);
            return 0;
        }

        size_t new_len = base_len + rep_len;
        char* next = (char*)malloc(new_len + 1);
        if (!next) {
            if (err && err_size > 0) snprintf(err, err_size, "out of memory");
            free(working);
            cJSON_Delete(root);
            return 0;
        }

        memcpy(next, working, prefix_len);
        if (rep_len > 0) memcpy(next + prefix_len, rep_str, rep_len);
        size_t suffix_len = work_len - prefix_len - find_len;
        if (suffix_len > 0) memcpy(next + prefix_len + rep_len, first_match + find_len, suffix_len);
        next[new_len] = '\0';

        free(working);
        working = next;
    }

    cJSON_Delete(root);
    *out_updated = working;
    return 1;
}

// True when the user pressed Ctrl+C while a shell command was running.
int was_interrupted(int status) {
#if defined(_WIN32)
    (void)status;
    return 0;
#else
    return (WIFSIGNALED(status) && WTERMSIG(status) == SIGINT) ||
           (WIFEXITED(status) && WEXITSTATUS(status) == 130);
#endif
}

// Verification only runs against real model output (or mocked transport hook); simulated output is placeholder text.
int verify_task(const char* project_path, const Task* task, char* feedback, size_t feedback_size, int* interrupted) {
    *interrupted = 0;
    if (task->verify[0] == '\0' || (!OLLAMA_ENABLED && !provider_has_transport_hook())) return 1;

    char command[2048];
    snprintf(command, sizeof(command), VERIFY_COMMAND_FORMAT, project_path, task->verify, VERIFY_OUTPUT_NAME);
    int status = system(command);

    char output_path[1024];
    join_path(output_path, sizeof(output_path), project_path, VERIFY_OUTPUT_NAME);

    if (status != 0) {
        *interrupted = was_interrupted(status);

        char* output = read_file(output_path);
        const char* tail = output ? output : "";
        size_t length = strlen(tail);
        if (length > 1500) tail += length - 1500;
        snprintf(feedback, feedback_size, "The verification command `%s` failed with this output:\n%s",
                 task->verify, tail);
        free(output);
    }
    remove(output_path);
    return status == 0;
}

// ==========================================
//      Logs & Progress State
// ==========================================
void format_time(char* out, size_t size) {
    time_t now = time(NULL);
    strftime(out, size, "%Y-%m-%d %H:%M:%S", localtime(&now));
}

void sanitize_name(const char* source, char* out, size_t size) {
    size_t i = 0;
    for (; source[i] && i + 1 < size; i++) {
        unsigned char c = (unsigned char)source[i];
        out[i] = (isalnum(c) || c == '.' || c == '-' || c == '_') ? (char)c : '_';
    }
    out[i] = '\0';
}

// One file per task and attempt in <project>/logs/, so a failure can be debugged afterwards.
void write_attempt_log(const char* project_path, const Task* task, int attempt, const char* model,
                       const char* feedback, const char* output, const char* errors, const char* result) {
    char directory[1024], base[64], name[128], path[1300], stamp[32];
    join_path(directory, sizeof(directory), project_path, LOG_DIR_NAME);
    MKDIR(directory);

    sanitize_name(task_label(task), base, sizeof(base));
    snprintf(name, sizeof(name), "%s.attempt%d.log", base, attempt);
    join_path(path, sizeof(path), directory, name);

    FILE *f = fopen(path, "w");
    if (!f) return;

    format_time(stamp, sizeof(stamp));
    fprintf(f, "time: %s\nmodel: %s\ntask: %s\nattempt: %d/%d\nresult: %s\n\n",
            stamp, model, task_label(task), attempt, MAX_ATTEMPTS, result);
    fprintf(f, "--- feedback given to the model ---\n%s\n\n", feedback);
    fprintf(f, "--- model output ---\n%s\n\n", output ? output : "(none)");
    fprintf(f, "--- ollama stderr ---\n%s\n", errors ? errors : "(none)");
    fclose(f);
}

// Where the run stopped, so the next run can pick up exactly there.
void save_state(const char* project_path, const char* status, const char* task, int attempts, const char* reason) {
    char path[1024], number[16], stamp[32], short_reason[200];
    join_path(path, sizeof(path), project_path, STATE_NAME);

    snprintf(number, sizeof(number), "%d", attempts);
    format_time(stamp, sizeof(stamp));
    snprintf(short_reason, sizeof(short_reason), "%.*s", (int)strcspn(reason, "\r\n"), reason);

    kv_set(path, "status", status);
    kv_set(path, "task", task);
    kv_set(path, "attempts", number);
    kv_set(path, "reason", short_reason);
    kv_set(path, "updated", stamp);
}

void log_progress(const char* project_path, const Task* task, int attempts, TaskResult result) {
    FILE *f = open_project_file(project_path, "progress_log.md", "a");
    if (!f) return;

    char stamp[32];
    format_time(stamp, sizeof(stamp));

    if (result == TASK_DONE) {
        fprintf(f, "- %s [done] %s (attempts: %d): %s\n", stamp, task_label(task), attempts, task->description);
    } else if (result == TASK_FAILED) {
        fprintf(f, "- %s [FAILED] %s after %d attempts, see %s/: %s\n",
                stamp, task_label(task), attempts, LOG_DIR_NAME, task->description);
    } else if (result == TASK_PAUSED) {
        fprintf(f, "- %s [paused] before finishing %s\n", stamp, task_label(task));
    } else {
        fprintf(f, "- %s [ollama error] on %s, see %s/\n", stamp, task_label(task), LOG_DIR_NAME);
    }
    fclose(f);
}

int pause_pending(const char* project_path) {
    char path[1024];
    join_path(path, sizeof(path), project_path, PAUSE_NAME);
    return pause_requested || file_exists(path);
}

// ==========================================
//      Task Execution
// ==========================================
// A command task (RUN) runs a shell command inside the project folder, no model involved.
TaskResult execute_command_task(const char* project_path, const Task* task, int* attempts_used) {
    char command[2048], output_path[1024];
    snprintf(command, sizeof(command), VERIFY_COMMAND_FORMAT, project_path, task->verify, VERIFY_OUTPUT_NAME);
    join_path(output_path, sizeof(output_path), project_path, VERIFY_OUTPUT_NAME);

    TaskResult result = TASK_FAILED;
    *attempts_used = 0;

    for (int attempt = 1; attempt <= MAX_ATTEMPTS && result == TASK_FAILED; attempt++) {
        if (pause_pending(project_path)) {
            result = TASK_PAUSED;
            break;
        }

        *attempts_used = attempt;
        agent_report(attempt == 1 ? "running" : "retrying", 0, 0, task, attempt, 0, 0, 0, "");
        printf("%s %d/%d\n", ui_strings[57], attempt, MAX_ATTEMPTS);
        save_state(project_path, "running", task_label(task), attempt, "");

        int status = system(command);
        if (was_interrupted(status) || pause_requested) {
            result = TASK_PAUSED;
            break;
        }

        char* output = read_file(output_path);
        remove(output_path);
        write_attempt_log(project_path, task, attempt, "(shell command)", "", output, "",
                          status == 0 ? "ok" : "the command failed");
        free(output);

        if (status == 0) {
            result = TASK_DONE;
        } else if (attempt < MAX_ATTEMPTS) {
            sleep_seconds(1);
        }
    }
    return result;
}

static char* agent_dup_redacted(const char* text, const char* secret) {
    if (!text) return NULL;
    if (!secret || strlen(secret) < 4) return provider_strdup(text);
    char* copy = provider_strdup(text);
    if (!copy) return NULL;
    size_t cap = strlen(copy) + 1;
    /* Reserve room in case short secret expands into "[REDACTED]" */
    size_t slen = strlen(secret);
    if (slen < 10) {
        size_t hits = 0;
        const char* p = copy;
        while ((p = strstr(p, secret)) != NULL) {
            hits++;
            p += slen;
        }
        if (hits > 0) {
            size_t grown_cap = cap + hits * (10 - slen);
            char* grown = (char*)realloc(copy, grown_cap);
            if (grown) {
                copy = grown;
                cap = grown_cap;
            }
        }
    }
    provider_redact_secret_buf(copy, cap, secret);
    return copy;
}

static void agent_write_redacted_attempt_log(const char* project_path, const Task* task, int attempt,
                                             const char* model, const char* feedback,
                                             const char* output, const char* errors,
                                             const char* result, const char* api_key) {
    if (!api_key || strlen(api_key) < 4) {
        write_attempt_log(project_path, task, attempt, model, feedback, output, errors, result);
        return;
    }
    char* safe_fb = agent_dup_redacted(feedback ? feedback : "", api_key);
    char* safe_out = agent_dup_redacted(output, api_key);
    char* safe_err = agent_dup_redacted(errors, api_key);
    char* safe_res = agent_dup_redacted(result ? result : "", api_key);
    write_attempt_log(project_path, task, attempt, model,
                      safe_fb ? safe_fb : "", safe_out, safe_err, safe_res ? safe_res : "");
    free(safe_fb);
    free(safe_out);
    free(safe_err);
    free(safe_res);
}

static int agent_looks_like_edit_json(const char* text) {
    if (!text || !text[0]) return 0;
    cJSON* root = cJSON_Parse(text);
    if (!root) return 0;
    int is_edit_obj = cJSON_IsObject(root) &&
                      cJSON_GetObjectItemCaseSensitive(root, "mode") != NULL;
    cJSON_Delete(root);
    return is_edit_obj;
}

static void agent_resolve_effective_key(const ProviderConfig* cfg, char* out, size_t size) {
    if (!out || size == 0) return;
    out[0] = '\0';
    if (!cfg || cfg->kind == PROVIDER_OLLAMA) return;
    if (cfg->api_key[0] != '\0') {
        snprintf(out, size, "%s", cfg->api_key);
    } else {
        provider_resolve_api_key(cfg->kind, out, size);
    }
}

// Writes one file with the configured provider. Retries with rolling history and
// error feedback. Keeps local Ollama models warm across retries and unloads once
// when the task finishes. A task that does not succeed leaves the target file intact.
static TaskResult execute_file_task_with_provider(const ProviderConfig* provider_cfg,
                                                  const char* project_path,
                                                  const Task* task,
                                                  int* attempts_used,
                                                  char* error_line,
                                                  size_t error_size) {
    char target_path[1024], payload_path[1024], stderr_path[1024];
    join_path(target_path, sizeof(target_path), project_path, task->file);
    join_path(payload_path, sizeof(payload_path), project_path, PAYLOAD_NAME);
    join_path(stderr_path, sizeof(stderr_path), project_path, STDERR_NAME);

    ProviderConfig call_cfg = *provider_cfg;
    if (call_cfg.kind == PROVIDER_OLLAMA) {
        call_cfg.keep_alive_seconds = 300;
    }
    char effective_key[256] = "";
    agent_resolve_effective_key(&call_cfg, effective_key, sizeof(effective_key));

    const char* model_label = call_cfg.model[0] ? call_cfg.model : provider_default_model(call_cfg.kind);
    size_t max_file_bytes = (call_cfg.kind == PROVIDER_OLLAMA)
                                ? LOCAL_MAX_FILE_BYTES
                                : ONLINE_MAX_FILE_BYTES;

    char* original = read_file(target_path);
    size_t orig_len = original ? strlen(original) : 0;
    int target_truncated = (original != NULL && orig_len > max_file_bytes);
    int allow_full = !target_truncated;

    char feedback[2048] = "";
    RetryHistory history;
    memset(&history, 0, sizeof(history));
    TaskResult result = TASK_FAILED;
    int should_unload = 0;
    *attempts_used = 0;
    if (error_line && error_size > 0) error_line[0] = '\0';

    for (int attempt = 1; attempt <= MAX_ATTEMPTS; attempt++) {
        if (pause_pending(project_path)) {
            result = TASK_PAUSED;
            break;
        }

        *attempts_used = attempt;
        agent_report(attempt == 1 ? "running" : "retrying", 0, 0, task, attempt, 0, 0, 0, "");
        printf("%s %d/%d\n", ui_strings[57], attempt, MAX_ATTEMPTS);
        save_state(project_path, "running", task->file, attempt, "");

        int use_edit_mode = (original != NULL) &&
                            ((attempt >= 2 && orig_len > EDIT_MODE_THRESHOLD_BYTES) || target_truncated);

        if (!write_payload_ext(project_path, task, feedback, max_file_bytes, &history,
                               use_edit_mode, allow_full, 0, effective_key)) {
            if (error_line && error_size > 0) {
                snprintf(error_line, error_size, "cannot write %s", payload_path);
            }
            result = TASK_ERROR;
            break;
        }

        char* user_prompt = read_file(payload_path);
        if (!user_prompt) {
            if (error_line && error_size > 0) {
                snprintf(error_line, error_size, "cannot read %s", payload_path);
            }
            result = TASK_ERROR;
            break;
        }

        const char* system_prompt = NULL;
        if (use_edit_mode) {
            if (allow_full) {
                system_prompt =
                    "You are a coding agent updating one existing file.\n"
                    "Return valid JSON matching the schema with mode=\"edits\" "
                    "(unique find/replace snippets) or mode=\"full\" (complete file content).\n"
                    "Do not explain anything.";
            } else {
                system_prompt =
                    "You are a coding agent updating one existing file whose content was truncated in the prompt.\n"
                    "Return valid JSON matching the schema with mode=\"edits\" ONLY using unique "
                    "find/replace snippets. mode=\"full\" is FORBIDDEN because it would delete omitted lines.\n"
                    "Set content to an empty string \"\".";
            }
        } else {
            system_prompt =
                "You are a coding agent completing one task of a larger project.\n"
                "Reply with ONLY the complete final content of the file inside a single fenced code block.\n"
                "Do not explain anything and do not write any other file.";
        }

        ProviderRequest req;
        memset(&req, 0, sizeof(req));
        req.system_prompt = system_prompt;
        req.user_prompt = user_prompt;
        if (use_edit_mode) {
            req.json_schema = AGEMIR_EDIT_OR_FULL_SCHEMA;
            req.schema_name = "edit_or_full";
            req.stage_label = "editing_file";
        } else {
            req.stage_label = "writing_file";
        }

        ProviderResponse resp;
        memset(&resp, 0, sizeof(resp));

        printf("%s\n", ui_strings[13]);
        should_unload = 1;
        int ok = provider_complete(&call_cfg, &req, &resp);
        printf("%s\n", ui_strings[14]);
        free(user_prompt);

        char* code = NULL;
        int stop = 0;

        if (pause_requested) {
            result = TASK_PAUSED;
            stop = 1;
        } else if (!ok) {
            provider_redact_secret_buf(resp.error, sizeof(resp.error), effective_key);
            if (error_line && error_size > 0) {
                snprintf(error_line, error_size, "%s",
                         resp.error[0] ? resp.error : "provider request failed");
            }
            agent_write_redacted_attempt_log(project_path, task, attempt, model_label,
                                             feedback, NULL,
                                             (error_line && error_size > 0) ? error_line : resp.error,
                                             (error_line && error_size > 0) ? error_line : resp.error,
                                             effective_key);
            result = TASK_ERROR;
            stop = 1;
        } else if (!resp.text) {
            if (error_line && error_size > 0) {
                snprintf(error_line, error_size, "provider returned empty response");
            }
            agent_write_redacted_attempt_log(project_path, task, attempt, model_label,
                                             feedback, NULL, "provider returned empty response",
                                             "provider returned empty response",
                                             effective_key);
            result = TASK_ERROR;
            stop = 1;
        } else {
            char attempt_err[512] = "";
            if (use_edit_mode) {
                int applied = apply_structured_edits(original, resp.text, &code,
                                                     allow_full, attempt_err, sizeof(attempt_err));
                if (!applied) {
                    if (allow_full) {
                        /* Never overwrite target_path with a rejected edit-JSON envelope. */
                        if (agent_looks_like_edit_json(resp.text)) {
                            snprintf(feedback, sizeof(feedback), "%s",
                                     attempt_err[0] ? attempt_err : "Structured edit failed.");
                        } else {
                            code = extract_code_block(resp.text);
                            if (code && agent_looks_like_edit_json(code)) {
                                free(code);
                                code = NULL;
                            }
                            if (!code) {
                                snprintf(feedback, sizeof(feedback), "%s",
                                         attempt_err[0] ? attempt_err : "Structured edit failed.");
                            }
                        }
                    } else {
                        /* Truncated-file invariant: never fall back to full-file replacement. */
                        if (attempt_err[0] != '\0' &&
                            strstr(attempt_err, "truncated") == NULL &&
                            strstr(attempt_err, "valid JSON") == NULL &&
                            strstr(attempt_err, "mode must be") == NULL) {
                            snprintf(feedback, sizeof(feedback),
                                     "Input file was truncated; return unique find/replace edits only. Edit error: %s",
                                     attempt_err);
                        } else {
                            snprintf(feedback, sizeof(feedback),
                                     "Input file was truncated; return unique find/replace edits only");
                        }
                    }
                }
            } else {
                code = extract_code_block(resp.text);
                if (!code) {
                    snprintf(feedback, sizeof(feedback),
                             "Your reply did not contain a complete fenced code block with the file content.");
                    snprintf(attempt_err, sizeof(attempt_err),
                             "no complete fenced code block in the reply");
                }
            }

            if (!code) {
                provider_redact_secret_buf(feedback, sizeof(feedback), effective_key);
                provider_redact_secret_buf(attempt_err, sizeof(attempt_err), effective_key);
                agent_write_redacted_attempt_log(project_path, task, attempt, model_label,
                                                 feedback, resp.text, "",
                                                 attempt_err[0] ? attempt_err : feedback,
                                                 effective_key);
                retry_history_append(&history, attempt, feedback);
            } else {
                int interrupted = 0;
                char verify_feedback[2048] = "";
                write_text_file(target_path, code);
                if (verify_task(project_path, task, verify_feedback, sizeof(verify_feedback), &interrupted)) {
                    agent_write_redacted_attempt_log(project_path, task, attempt, model_label,
                                                     feedback, resp.text, "", "ok",
                                                     effective_key);
                    result = TASK_DONE;
                    stop = 1;
                } else if (interrupted) {
                    result = TASK_PAUSED;
                    stop = 1;
                } else {
                    provider_copy_redacted_snippet(verify_feedback, feedback,
                                                   sizeof(feedback), effective_key);
                    agent_write_redacted_attempt_log(project_path, task, attempt, model_label,
                                                     feedback, resp.text, "", feedback,
                                                     effective_key);
                    retry_history_append(&history, attempt, feedback);
                }
            }
        }

        free(code);
        provider_response_free(&resp);
        if (stop) break;
    }

    if (should_unload && call_cfg.kind == PROVIDER_OLLAMA) {
        provider_unload_model(&call_cfg);
    }

    if (result != TASK_DONE) {
        if (original) write_text_file(target_path, original);
        else remove(target_path);
    }

    memset(effective_key, 0, sizeof(effective_key));
    free(original);
    remove(payload_path);
    remove(stderr_path);
    return result;
}

TaskResult execute_file_task(const char* project_path, const char* model, const Task* task,
                             int* attempts_used, char* error_line, size_t error_size) {
    ProviderConfig cfg;
    provider_config_init(&cfg, PROVIDER_OLLAMA);
    if (model && model[0]) {
        snprintf(cfg.model, sizeof(cfg.model), "%s", model);
    }
    cfg.keep_alive_seconds = 300;
    return execute_file_task_with_provider(&cfg, project_path, task, attempts_used, error_line, error_size);
}

// ==========================================
//      Orchestrator Loop
// ==========================================
// Runs every pending task in order. It stops at the first task that keeps failing
// (nothing after it can be trusted), keeps the progress, and resumes from there next time.
int run_agent_with_provider(const ProviderConfig* provider_cfg, const char* project_path) {
    if (!provider_cfg || !project_path || !project_path[0]) {
        return 0;
    }

    char ledger_path[1024], state_path[1024], pause_path[1024], logs_path[1024];
    join_path(ledger_path, sizeof(ledger_path), project_path, "tasks.txt");
    join_path(state_path, sizeof(state_path), project_path, STATE_NAME);
    join_path(pause_path, sizeof(pause_path), project_path, PAUSE_NAME);
    join_path(logs_path, sizeof(logs_path), project_path, LOG_DIR_NAME);

    if (!file_exists(ledger_path)) {
        printf("%s\n", ui_strings[11]);
        return 0;
    }
    agent_report("preparing", 0, 0, NULL, 0, 0, 0, 0, "Preparing project run");
    if (provider_cfg->kind == PROVIDER_OLLAMA && !provider_has_transport_hook()) {
        if (!ensure_ollama_ready() || !ensure_model(provider_cfg->model)) {
            return 0;
        }
    }

    agent_report("scaffolding", 0, 0, NULL, 0, 0, 0, 0, "Creating project directories");
    scaffold_project_dirs(project_path, ledger_path);

    remove(pause_path);
    pause_requested = 0;
    signal(SIGINT, handle_interrupt);

    char previous_status[32] = "";
    char previous_task[512] = "";
    kv_get(state_path, "status", previous_status, sizeof(previous_status));
    kv_get(state_path, "task", previous_task, sizeof(previous_task));
    if (strcmp(previous_status, "finished") != 0 && previous_task[0] != '\0') {
        printf("%s %s\n", ui_strings[54], previous_task);
    }

    printf("%s\n", ui_strings[32]);
    ledger_reset_failed(ledger_path);

    const int total_tasks = ledger_pending_count(ledger_path);

    int completed = 0;
    int stopped = 0;
    Task task;
    memset(&task, 0, sizeof(task));

    char effective_key[256] = "";
    agent_resolve_effective_key(provider_cfg, effective_key, sizeof(effective_key));

    while (!stopped && ledger_next_pending(ledger_path, &task)) {
        agent_report("running", total_tasks, completed, &task, 0, 0, 0, 0, "");
        printf("\n%s %s\n", ui_strings[12], task.description);

        int attempts = 0;
        char error_line[256] = "";
        TaskResult result;
        if (task.is_command) {
            result = execute_command_task(project_path, &task, &attempts);
        } else {
            result = execute_file_task_with_provider(provider_cfg, project_path, &task,
                                                     &attempts, error_line, sizeof(error_line));
        }
        provider_redact_secret_buf(error_line, sizeof(error_line), effective_key);
        log_progress(project_path, &task, attempts, result);

        if (result == TASK_DONE) {
            ledger_mark(ledger_path, task.ledger_offset, 'x');
            completed++;
            agent_report("running", total_tasks, completed, &task, attempts, 0, 0, 0, "");
            printf("%s %s\n", ui_strings[29], task_label(&task));
        } else if (result == TASK_FAILED) {
            ledger_mark(ledger_path, task.ledger_offset, '!');
            save_state(project_path, "failed", task_label(&task), attempts, "the task kept failing");
            printf("\n%s %s\n%s\n%s %s\n", ui_strings[30], task_label(&task), ui_strings[51], ui_strings[52], logs_path);
            stopped = 1;
            agent_report("failed", total_tasks, completed, &task, attempts, 0, 0, 1, "the task kept failing");
        } else if (result == TASK_PAUSED) {
            save_state(project_path, "paused", task_label(&task), attempts, "paused by the user");
            printf("\n%s\n", ui_strings[53]);
            stopped = 1;
            agent_report("paused", total_tasks, completed, &task, attempts, 1, 0, 0, "paused by the user");
        } else {
            save_state(project_path, "error", task_label(&task), attempts, error_line);
            printf("\n%s %s\n%s\n%s %s\n", ui_strings[55], error_line, ui_strings[56], ui_strings[52], logs_path);
            stopped = 1;
            agent_report("failed", total_tasks, completed, &task, attempts, 0, 0, 1, error_line);
        }
    }

    if (!stopped) {
        save_state(project_path, "finished", "", 0, "");
        printf("\n%s (ok: %d)\n", ui_strings[31], completed);
        agent_report("completed", total_tasks, completed, NULL, 0, 0, 1, 0, "");
    }

    memset(effective_key, 0, sizeof(effective_key));
    signal(SIGINT, SIG_DFL);
    return 1;
}

int run_agent(const char* project_path, const char* model) {
    ProviderConfig cfg;
    provider_config_init(&cfg, PROVIDER_OLLAMA);
    if (model && model[0]) {
        snprintf(cfg.model, sizeof(cfg.model), "%s", model);
    }
    cfg.keep_alive_seconds = 300;
    return run_agent_with_provider(&cfg, project_path);
}

#endif
