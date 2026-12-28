#ifndef PROJECT_H
#define PROJECT_H

#include "utils.h"
#include "cJSON.h"
#include <stdarg.h>

#define MAX_TASKS 256
#define MAX_STYLE_BYTES 8192
#define MAX_PLANNED_FILES 128

typedef struct PlannedFile {
    char path[256];
    char responsibility[256];
} PlannedFile;

typedef struct ProjectSpec {
    char project_name[64];
    char objective[1024];
    char tech_stack[512];
    char rules[1024];
    int is_graphical;
} ProjectSpec;

// A task either writes one FILE with the model, or runs one shell command (RUN).
// Command tasks have an empty file and keep their command in "verify".
typedef struct {
    char goal[128];
    char description[512];
    char file[256];
    char reads[512];
    char verify[512];
    char ui[256];
    int is_command;
    long ledger_offset;
} Task;

typedef struct {
    char name[64];
    char objective[1024];
    char tech_stack[512];
    char rules[1024];
    char* style;
    int task_count;
    Task tasks[MAX_TASKS];
} Project;

const char* task_label(const Task* task) {
    return task->file[0] != '\0' ? task->file : task->verify;
}

// ==========================================
//      Template Parsing
// ==========================================
void append_field(char* field, size_t size, const char* value) {
    size_t length = strlen(field);
    if (length > 0 && length + 1 < size) {
        field[length++] = '\n';
        field[length] = '\0';
    }
    snprintf(field + length, size - length, "%s", value);
}

void append_dynamic(char** target, const char* line) {
    size_t old_length = *target ? strlen(*target) : 0;
    size_t added = strlen(line) + 2;
    char* grown = realloc(*target, old_length + added);
    if (!grown) return;

    snprintf(grown + old_length, added, "%s\n", line);
    *target = grown;
}

int valid_reads_list(const char* reads) {
    char list[512];
    snprintf(list, sizeof(list), "%s", reads);
    for (char* name = strtok(list, ","); name; name = strtok(NULL, ",")) {
        if (!is_safe_relative_path(trim(name))) return 0;
    }
    return 1;
}

// UI templates are plain file names that must exist in resources/UI_templates_Agents.
int valid_ui_list(const char* ui) {
    char list[256];
    snprintf(list, sizeof(list), "%s", ui);
    for (char* name = strtok(list, ","); name; name = strtok(NULL, ",")) {
        name = trim(name);
        if (!is_safe_relative_path(name) || strpbrk(name, "/\\") != NULL) return 0;

        char path[1024];
        join_path(path, sizeof(path), UI_TEMPLATES_DIR, name);
        if (!file_exists(path)) return 0;
    }
    return 1;
}

int validate_project(const Project* project, char* error, size_t error_size) {
    if (!is_valid_name(project->name)) {
        snprintf(error, error_size, "PROJECT_NAME must use only letters, numbers, '_' and '-'");
        return 0;
    }
    if (project->objective[0] == '\0') {
        snprintf(error, error_size, "OBJECTIVE is empty");
        return 0;
    }
    if (project->tech_stack[0] == '\0') {
        snprintf(error, error_size, "TECH_STACK is empty");
        return 0;
    }
    if (project->task_count == 0) {
        snprintf(error, error_size, "no TASK found");
        return 0;
    }

    for (int i = 0; i < project->task_count; i++) {
        const Task* task = &project->tasks[i];
        if (task->is_command) {
            if (task->file[0] != '\0') {
                snprintf(error, error_size, "task %d: use either FILE or RUN, not both", i + 1);
                return 0;
            }
            if (task->verify[0] == '\0') {
                snprintf(error, error_size, "task %d: RUN is empty", i + 1);
                return 0;
            }
            continue;
        }
        if (!is_safe_relative_path(task->file)) {
            snprintf(error, error_size, "task %d: needs a FILE (relative path inside the project) or a RUN command", i + 1);
            return 0;
        }
        if (!valid_reads_list(task->reads)) {
            snprintf(error, error_size, "task %d: READS must be relative paths separated by commas", i + 1);
            return 0;
        }
        if (!valid_ui_list(task->ui)) {
            snprintf(error, error_size, "task %d: UI must list file names that exist in %s", i + 1, UI_TEMPLATES_DIR);
            return 0;
        }
    }
    return 1;
}

static int planner_is_end_style_line(const char* line, size_t line_len) {
    size_t start = 0;
    size_t end = line_len;
    while (start < end && isspace((unsigned char)line[start])) start++;
    while (end > start && isspace((unsigned char)line[end - 1])) end--;
    return (end - start) == 9 && strncmp(line + start, "END_STYLE", 9) == 0;
}

static char* project_read_line(FILE* f, int* out_failed) {
    if (out_failed) *out_failed = 0;
    if (!f) {
        if (out_failed) *out_failed = 1;
        return NULL;
    }

    size_t cap = 256;
    size_t len = 0;
    char* buf = malloc(cap);
    if (!buf) {
        if (out_failed) *out_failed = 1;
        return NULL;
    }

    int ch;
    while ((ch = fgetc(f)) != EOF) {
        if (len + 1 >= cap) {
            if (cap > ((size_t)-1) / 2) {
                free(buf);
                if (out_failed) *out_failed = 1;
                return NULL;
            }
            size_t new_cap = cap * 2;
            char* grown = realloc(buf, new_cap);
            if (!grown) {
                free(buf);
                if (out_failed) *out_failed = 1;
                return NULL;
            }
            buf = grown;
            cap = new_cap;
        }
        buf[len++] = (char)ch;
        if (ch == '\n') break;
    }

    if (len == 0 && ch == EOF) {
        free(buf);
        if (ferror(f) && out_failed) *out_failed = 1;
        return NULL;
    }
    buf[len] = '\0';
    return buf;
}

int parse_template(const char* path, Project* project, char* error, size_t error_size) {
    FILE *f = fopen(path, "r");
    if (!f) {
        snprintf(error, error_size, "could not read %s", path);
        return 0;
    }

    char* line = NULL;
    char goal[128] = "";
    int in_style = 0;
    int line_number = 0;
    int ok = 1;
    int read_failed = 0;

    while (ok && (line = project_read_line(f, &read_failed)) != NULL) {
        line_number++;
        line[strcspn(line, "\r\n")] = '\0';

        if (in_style) {
            if (planner_is_end_style_line(line, strlen(line))) {
                in_style = 0;
            } else {
                append_dynamic(&project->style, line);
            }
            free(line);
            line = NULL;
            continue;
        }

        char* text = trim(line);
        if (text[0] == '\0' || text[0] == '#') {
            free(line);
            line = NULL;
            continue;
        }

        char* colon = strchr(text, ':');
        if (!colon) {
            snprintf(error, error_size, "line %d: expected FIELD: value", line_number);
            ok = 0;
            break;
        }

        *colon = '\0';
        char* key = trim(text);
        char* value = trim(colon + 1);
        for (char* c = value; *c; c++) {
            if (*c == '\t') *c = ' ';
        }

        if (strcmp(key, "PROJECT_NAME") == 0) {
            snprintf(project->name, sizeof(project->name), "%s", value);
        } else if (strcmp(key, "OBJECTIVE") == 0) {
            append_field(project->objective, sizeof(project->objective), value);
        } else if (strcmp(key, "TECH_STACK") == 0) {
            append_field(project->tech_stack, sizeof(project->tech_stack), value);
        } else if (strcmp(key, "RULES") == 0) {
            append_field(project->rules, sizeof(project->rules), value);
        } else if (strcmp(key, "STYLE") == 0) {
            in_style = 1;
        } else if (strcmp(key, "GOAL") == 0) {
            snprintf(goal, sizeof(goal), "%s", value);
        } else if (strcmp(key, "TASK") == 0) {
            if (goal[0] == '\0') {
                snprintf(error, error_size, "line %d: TASK before any GOAL", line_number);
                ok = 0;
            } else if (project->task_count >= MAX_TASKS) {
                snprintf(error, error_size, "too many tasks (max %d)", MAX_TASKS);
                ok = 0;
            } else {
                Task* task = &project->tasks[project->task_count++];
                snprintf(task->goal, sizeof(task->goal), "%s", goal);
                snprintf(task->description, sizeof(task->description), "%s", value);
            }
        } else if (strcmp(key, "FILE") == 0 || strcmp(key, "READS") == 0 || strcmp(key, "VERIFY") == 0 ||
                   strcmp(key, "RUN") == 0 || strcmp(key, "UI") == 0) {
            if (project->task_count == 0) {
                snprintf(error, error_size, "line %d: %s before any TASK", line_number, key);
                ok = 0;
            } else {
                Task* task = &project->tasks[project->task_count - 1];
                if (strcmp(key, "FILE") == 0) {
                    snprintf(task->file, sizeof(task->file), "%s", value);
                } else if (strcmp(key, "READS") == 0) {
                    snprintf(task->reads, sizeof(task->reads), "%s", value);
                } else if (strcmp(key, "UI") == 0) {
                    snprintf(task->ui, sizeof(task->ui), "%s", value);
                } else if (strcmp(key, "RUN") == 0) {
                    snprintf(task->verify, sizeof(task->verify), "%s", value);
                    task->is_command = 1;
                } else if (task->is_command) {
                    snprintf(error, error_size, "line %d: VERIFY cannot be used in a RUN task", line_number);
                    ok = 0;
                } else {
                    snprintf(task->verify, sizeof(task->verify), "%s", value);
                }
            }
        } else {
            snprintf(error, error_size, "line %d: unknown field '%s'", line_number, key);
            ok = 0;
        }

        free(line);
        line = NULL;
    }
    free(line);
    if (ok && read_failed) {
        snprintf(error, error_size, "failed to read line %d from %s", line_number + 1, path);
        ok = 0;
    }
    fclose(f);

    if (ok && in_style) {
        snprintf(error, error_size, "STYLE block is never closed with END_STYLE");
        ok = 0;
    }
    return ok && validate_project(project, error, error_size);
}

// ==========================================
//      Project Files
// ==========================================
FILE* open_project_file(const char* project_path, const char* name, const char* mode) {
    char path[1024];
    join_path(path, sizeof(path), project_path, name);
    return fopen(path, mode);
}

// Copies the UI templates the tasks ask for, and the asset links, into the project.
void copy_ui_templates(const Project* project, const char* project_path) {
    int uses_ui = 0;

    for (int i = 0; i < project->task_count; i++) {
        if (project->tasks[i].ui[0] == '\0') continue;
        uses_ui = 1;

        char list[256];
        snprintf(list, sizeof(list), "%s", project->tasks[i].ui);
        for (char* name = strtok(list, ","); name; name = strtok(NULL, ",")) {
            name = trim(name);
            char source[1024], destination[1024], relative[512];
            join_path(source, sizeof(source), UI_TEMPLATES_DIR, name);
            snprintf(relative, sizeof(relative), "templates/ui/%s", name);
            join_path(destination, sizeof(destination), project_path, relative);
            make_parent_dirs(destination);
            copy_file(source, destination);
        }
    }

    if (uses_ui && file_exists(ASSET_SOURCES_PATH)) {
        char destination[1024];
        join_path(destination, sizeof(destination), project_path, "templates/asset_links.txt");
        copy_file(ASSET_SOURCES_PATH, destination);
    }
}

int write_project_files(const Project* project, const char* template_path,
                        const char* project_path, char* error, size_t error_size) {
    char path[1024];
    join_path(path, sizeof(path), project_path, "tasks.txt");
    if (file_exists(path)) {
        snprintf(error, error_size, "%s already contains a project (tasks.txt exists)", project_path);
        return 0;
    }

    join_path(path, sizeof(path), project_path, "templates");
    MKDIR(path);

    FILE *context = open_project_file(project_path, "context.md", "w");
    FILE *style = open_project_file(project_path, "templates/ui_guidelines.md", "w");
    FILE *ledger = open_project_file(project_path, "tasks.txt", "w");
    FILE *progress_log = open_project_file(project_path, "progress_log.md", "w");

    if (!context || !style || !ledger || !progress_log) {
        if (context) fclose(context);
        if (style) fclose(style);
        if (ledger) fclose(ledger);
        if (progress_log) fclose(progress_log);
        snprintf(error, error_size, "could not write files in %s", project_path);
        return 0;
    }

    fprintf(context, "# %s\n\n## Objective\n%s\n\n## Tech Stack\n%s\n\n## Rules\n%s\n",
            project->name, project->objective, project->tech_stack, project->rules);

    fputs(project->style ? project->style : "No style guidelines provided.\n", style);

    const char* last_goal = "";
    for (int i = 0; i < project->task_count; i++) {
        const Task* task = &project->tasks[i];
        if (strcmp(task->goal, last_goal) != 0) {
            fprintf(ledger, "# %s\n", task->goal);
            last_goal = task->goal;
        }
        fprintf(ledger, "[ ]\t%s\t%s\t%s\t%s\t%s\n",
                task->file, task->reads, task->verify, task->ui, task->description);
    }

    fprintf(progress_log, "# Progress Log\n\n");

    fclose(context);
    fclose(style);
    fclose(ledger);
    fclose(progress_log);

    copy_ui_templates(project, project_path);

    join_path(path, sizeof(path), project_path, "template.txt");
    copy_file(template_path, path);
    return 1;
}

int import_project(const char* template_path, const char* project_path) {
    Project* project = calloc(1, sizeof(Project));
    if (!project) return 0;

    char error[256] = "";
    char resolved[1024];
    int ok = parse_template(template_path, project, error, sizeof(error));

    if (ok) {
        MKDIR(project_path);
        resolve_path(project_path, resolved, sizeof(resolved));
        ok = write_project_files(project, template_path, resolved, error, sizeof(error));
    }

    if (ok) {
        config_register_project(project->name, resolved);
        printf("%s %s -> %s\n", ui_strings[28], project->name, resolved);
    } else {
        printf("%s %s\n", ui_strings[27], error);
    }

    free(project->style);
    free(project);
    return ok;
}

// ==========================================
//      Task Ledger (tasks.txt)
//      "# Goal title" lines group tasks.
//      Task lines: [ ] pending, [x] done, [!] failed, then tab-separated
//      file, reads, verify (or the RUN command), ui and description.
//      Ledgers written before the ui column existed have 5 columns and still load.
// ==========================================
int parse_ledger_line(char* line, Task* task) {
    char* fields[6];
    int count = 0;
    char* cursor = line;

    fields[count++] = cursor;
    while (count < 6 && (cursor = strchr(cursor, '\t')) != NULL) {
        *cursor++ = '\0';
        fields[count++] = cursor;
    }
    if (count < 5) return 0;

    snprintf(task->file, sizeof(task->file), "%s", fields[1]);
    snprintf(task->reads, sizeof(task->reads), "%s", fields[2]);
    snprintf(task->verify, sizeof(task->verify), "%s", fields[3]);
    if (count == 6) {
        snprintf(task->ui, sizeof(task->ui), "%s", fields[4]);
        snprintf(task->description, sizeof(task->description), "%s", fields[5]);
    } else {
        task->ui[0] = '\0';
        snprintf(task->description, sizeof(task->description), "%s", fields[4]);
    }
    task->is_command = task->file[0] == '\0';
    return 1;
}

int ledger_next_pending(const char* ledger_path, Task* task) {
    FILE *f = fopen(ledger_path, "rb");
    if (!f) return 0;

    char line[4096];
    char goal[128] = "";
    int found = 0;

    while (!found) {
        long line_start = ftell(f);
        if (!fgets(line, sizeof(line), f)) break;
        line[strcspn(line, "\r\n")] = '\0';

        if (line[0] == '#') {
            snprintf(goal, sizeof(goal), "%s", trim(line + 1));
        } else if (strncmp(line, "[ ]", 3) == 0 && parse_ledger_line(line, task)) {
            snprintf(task->goal, sizeof(task->goal), "%s", goal);
            task->ledger_offset = line_start;
            found = 1;
        }
    }
    fclose(f);
    return found;
}

int ledger_pending_count(const char* ledger_path) {
    FILE *f = fopen(ledger_path, "rb");
    if (!f) return 0;
    int count = 0;
    char line[4096];
    while (fgets(line, sizeof(line), f)) {
        if (strncmp(line, "[ ]", 3) == 0) count++;
    }
    fclose(f);
    return count;
}

void ledger_mark(const char* ledger_path, long offset, char marker) {
    FILE *f = fopen(ledger_path, "r+b");
    if (!f) return;
    fseek(f, offset + 1, SEEK_SET);
    fputc(marker, f);
    fclose(f);
}

void ledger_reset_failed(const char* ledger_path) {
    long offsets[MAX_TASKS];
    int count = 0;

    FILE *f = fopen(ledger_path, "rb");
    if (!f) return;

    char line[4096];
    while (count < MAX_TASKS) {
        long line_start = ftell(f);
        if (!fgets(line, sizeof(line), f)) break;
        if (strncmp(line, "[!]", 3) == 0) offsets[count++] = line_start;
    }
    fclose(f);

    for (int i = 0; i < count; i++) {
        ledger_mark(ledger_path, offsets[i], ' ');
    }
}

void ledger_write_built_summary(FILE* out, const char* ledger_path, const char* reads) {
    FILE *f = fopen(ledger_path, "rb");
    if (!f) return;

    char line[4096];
    int any = 0;
    while (fgets(line, sizeof(line), f)) {
        line[strcspn(line, "\r\n")] = '\0';
        Task task;
        if (strncmp(line, "[x]", 3) != 0 || !parse_ledger_line(line, &task) || task.is_command) continue;

        char list[512];
        snprintf(list, sizeof(list), "%s", reads);
        for (char* name = strtok(list, ","); name; name = strtok(NULL, ",")) {
            if (strcmp(trim(name), task.file) == 0) {
                fprintf(out, "- %s\n", task.file);
                any = 1;
                break;
            }
        }
    }
    fclose(f);
    if (!any) fprintf(out, "(none of this task's dependencies are marked complete)\n");
}

// ==========================================
//      Layered Planner JSON Parsing,
//      Multi-Error Validator & Compiler
// ==========================================
static void planner_append_error(char* buf, size_t buf_size, const char* fmt, ...) {
    if (!buf || buf_size == 0) return;

    size_t len = strlen(buf);
    if (len >= buf_size - 1) return;

    if (len > 0) {
        buf[len++] = '\n';
        buf[len] = '\0';
        if (len >= buf_size - 1) return;
    }

    va_list args;
    va_start(args, fmt);
    int written = vsnprintf(buf + len, buf_size - len, fmt, args);
    va_end(args);

    if (written < 0) {
        buf[len] = '\0';
    }
}

static void planner_sanitize_single_line(char* text) {
    for (char* c = text; *c; c++) {
        if (*c == '\r' || *c == '\n' || *c == '\t') *c = ' ';
    }
}

static int planner_copy_sanitized_line(const char* src, char* out, size_t out_size,
                                       int trim_ends) {
    if (!src || !out || out_size == 0) return 0;

    size_t start = 0;
    size_t end = strlen(src);
    if (trim_ends) {
        while (start < end && isspace((unsigned char)src[start])) start++;
        while (end > start && isspace((unsigned char)src[end - 1])) end--;
    }

    size_t len = end - start;
    if (len >= out_size) return 0;

    for (size_t i = 0; i < len; i++) {
        char ch = src[start + i];
        out[i] = (ch == '\r' || ch == '\n' || ch == '\t') ? ' ' : ch;
    }
    out[len] = '\0';
    return 1;
}

static int planner_join_json_lines(const cJSON* arr, char* out, size_t out_size,
                                   int required, const char* field_name,
                                   char* err, size_t err_size) {
    if (!out || out_size == 0) return 0;
    out[0] = '\0';

    if (!cJSON_IsArray(arr)) {
        planner_append_error(err, err_size, "%s must be an array of strings", field_name);
        return 0;
    }

    size_t pos = 0;
    const cJSON* item = NULL;
    cJSON_ArrayForEach(item, arr) {
        if (!cJSON_IsString(item) || !item->valuestring) {
            planner_append_error(err, err_size, "%s must contain only strings", field_name);
            return 0;
        }

        const char* raw = item->valuestring;
        size_t start = 0;
        size_t end = strlen(raw);
        while (start < end && isspace((unsigned char)raw[start])) start++;
        while (end > start && isspace((unsigned char)raw[end - 1])) end--;
        size_t len = end - start;
        if (len == 0) continue;

        size_t needed = (pos > 0 ? 1u : 0u) + len;
        if (pos + needed >= out_size) {
            planner_append_error(err, err_size, "%s exceeds %zu bytes",
                                 field_name, out_size - 1);
            return 0;
        }

        if (pos > 0) out[pos++] = '\n';
        for (size_t i = 0; i < len; i++) {
            char ch = raw[start + i];
            out[pos++] = (ch == '\r' || ch == '\n' || ch == '\t') ? ' ' : ch;
        }
        out[pos] = '\0';
    }

    if (required && pos == 0) {
        planner_append_error(err, err_size, "%s must not be empty", field_name);
        return 0;
    }
    return 1;
}

static int planner_join_json_csv(const cJSON* arr, char* out, size_t out_size,
                                 const char* field_name, int task_num,
                                 char* err, size_t err_size) {
    if (!out || out_size == 0) return 0;
    out[0] = '\0';

    if (!cJSON_IsArray(arr)) {
        planner_append_error(err, err_size, "task %d: %s must be an array of strings",
                             task_num, field_name);
        return 0;
    }

    size_t pos = 0;
    int ok = 1;
    const cJSON* item = NULL;
    cJSON_ArrayForEach(item, arr) {
        if (!cJSON_IsString(item) || !item->valuestring) {
            planner_append_error(err, err_size, "task %d: %s must contain only strings",
                                 task_num, field_name);
            ok = 0;
            continue;
        }

        const char* raw = item->valuestring;
        size_t start = 0;
        size_t end = strlen(raw);
        while (start < end && isspace((unsigned char)raw[start])) start++;
        while (end > start && isspace((unsigned char)raw[end - 1])) end--;
        size_t len = end - start;
        if (len == 0) continue;

        int item_bad = 0;
        for (size_t i = 0; i < len; i++) {
            char ch = raw[start + i];
            if (ch == ',' || ch == '\r' || ch == '\n' || ch == '\t') {
                planner_append_error(err, err_size,
                                     "task %d: %s entries must not contain commas or control characters",
                                     task_num, field_name);
                ok = 0;
                item_bad = 1;
                break;
            }
        }
        if (item_bad) continue;

        size_t needed = (pos > 0 ? 1u : 0u) + len;
        if (pos + needed >= out_size) {
            planner_append_error(err, err_size, "task %d: %s exceeds %zu bytes",
                                 task_num, field_name, out_size - 1);
            return 0;
        }

        if (pos > 0) out[pos++] = ',';
        memcpy(out + pos, raw + start, len);
        pos += len;
        out[pos] = '\0';
    }
    return ok;
}

static int planner_buf_append(char** buf, size_t* len, size_t* cap,
                              const char* text, size_t text_len) {
    if (*len + text_len + 1 > *cap) {
        size_t new_cap = *cap > 0 ? *cap : 512;
        while (new_cap < *len + text_len + 1) {
            if (new_cap > ((size_t)-1) / 2) return 0;
            new_cap *= 2;
        }
        char* grown = realloc(*buf, new_cap);
        if (!grown) return 0;
        *buf = grown;
        *cap = new_cap;
    }
    if (text_len > 0) {
        memcpy(*buf + *len, text, text_len);
        *len += text_len;
    }
    (*buf)[*len] = '\0';
    return 1;
}

static int planner_buf_append_str(char** buf, size_t* len, size_t* cap, const char* s) {
    return planner_buf_append(buf, len, cap, s, strlen(s));
}

static int planner_buf_append_field_lines(char** buf, size_t* len, size_t* cap,
                                          const char* key, const char* value) {
    if (!value || value[0] == '\0') return 1;
    const char* cursor = value;
    while (*cursor) {
        const char* nl = strchr(cursor, '\n');
        size_t line_len = nl ? (size_t)(nl - cursor) : strlen(cursor);
        if (line_len > 0) {
            if (!planner_buf_append_str(buf, len, cap, key) ||
                !planner_buf_append_str(buf, len, cap, ": ") ||
                !planner_buf_append(buf, len, cap, cursor, line_len) ||
                !planner_buf_append(buf, len, cap, "\n", 1)) {
                return 0;
            }
        }
        cursor += line_len;
        if (nl) cursor++;
    }
    return 1;
}

int parse_spec_json(const char* json, const char* forced_name, ProjectSpec* out,
                    char* err, size_t err_size) {
    if (err && err_size > 0) err[0] = '\0';
    if (!json || !forced_name || !out) {
        planner_append_error(err, err_size, "invalid arguments to parse_spec_json");
        return 0;
    }

    memset(out, 0, sizeof(*out));

    if (!is_valid_name(forced_name) || strlen(forced_name) >= sizeof(out->project_name)) {
        planner_append_error(err, err_size,
                             "PROJECT_NAME must use only letters, numbers, '_' and '-' and fit %zu bytes",
                             sizeof(out->project_name) - 1);
        return 0;
    }

    cJSON* root = cJSON_Parse(json);
    if (!root || !cJSON_IsObject(root)) {
        cJSON_Delete(root);
        planner_append_error(err, err_size, "spec JSON must be a valid JSON object");
        return 0;
    }

    int ok = 1;
    const cJSON* objectives = cJSON_GetObjectItemCaseSensitive(root, "objectives");
    const cJSON* tech_stack = cJSON_GetObjectItemCaseSensitive(root, "tech_stack");
    const cJSON* rules = cJSON_GetObjectItemCaseSensitive(root, "rules");
    const cJSON* is_graphical = cJSON_GetObjectItemCaseSensitive(root, "is_graphical");

    if (!planner_join_json_lines(objectives, out->objective, sizeof(out->objective),
                                 1, "objectives", err, err_size)) {
        ok = 0;
    }
    if (!planner_join_json_lines(tech_stack, out->tech_stack, sizeof(out->tech_stack),
                                 1, "tech_stack", err, err_size)) {
        ok = 0;
    }
    if (!planner_join_json_lines(rules, out->rules, sizeof(out->rules),
                                 0, "rules", err, err_size)) {
        ok = 0;
    }
    if (!cJSON_IsBool(is_graphical)) {
        planner_append_error(err, err_size, "is_graphical must be a boolean");
        ok = 0;
    } else {
        out->is_graphical = cJSON_IsTrue(is_graphical) ? 1 : 0;
    }

    cJSON_Delete(root);

    if (!ok) {
        memset(out, 0, sizeof(*out));
        return 0;
    }

    snprintf(out->project_name, sizeof(out->project_name), "%s", forced_name);
    return 1;
}

int parse_architecture_json(const char* json, PlannedFile* files, int max_files,
                            int* out_count, char** out_style,
                            char* err, size_t err_size) {
    if (err && err_size > 0) err[0] = '\0';
    if (out_count) *out_count = 0;
    if (out_style) *out_style = NULL;

    if (!json || !files || max_files <= 0 || !out_count || !out_style) {
        planner_append_error(err, err_size, "invalid arguments to parse_architecture_json");
        return 0;
    }

    cJSON* root = cJSON_Parse(json);
    if (!root || !cJSON_IsObject(root)) {
        cJSON_Delete(root);
        planner_append_error(err, err_size, "architecture JSON must be a valid JSON object");
        return 0;
    }

    int ok = 1;
    const cJSON* files_arr = cJSON_GetObjectItemCaseSensitive(root, "files");
    const cJSON* style_item = cJSON_GetObjectItemCaseSensitive(root, "style_contract");

    if (!cJSON_IsArray(files_arr)) {
        planner_append_error(err, err_size, "files must be a non-empty array");
        ok = 0;
    } else {
        int count = cJSON_GetArraySize(files_arr);
        if (count == 0) {
            planner_append_error(err, err_size, "files must not be empty");
            ok = 0;
        } else if (count > max_files) {
            planner_append_error(err, err_size, "files count %d exceeds limit %d",
                                 count, max_files);
            ok = 0;
        } else {
            int idx = 0;
            const cJSON* entry = NULL;
            cJSON_ArrayForEach(entry, files_arr) {
                if (!cJSON_IsObject(entry)) {
                    planner_append_error(err, err_size, "files[%d] must be an object", idx);
                    ok = 0;
                    idx++;
                    continue;
                }
                const cJSON* path_item = cJSON_GetObjectItemCaseSensitive(entry, "path");
                const cJSON* resp_item = cJSON_GetObjectItemCaseSensitive(entry, "responsibility");

                if (!cJSON_IsString(path_item) || !path_item->valuestring ||
                    path_item->valuestring[0] == '\0') {
                    planner_append_error(err, err_size, "files[%d].path must be a non-empty string", idx);
                    ok = 0;
                } else if (strpbrk(path_item->valuestring, "\r\n\t") != NULL ||
                           !is_safe_relative_path(path_item->valuestring)) {
                    planner_append_error(err, err_size,
                                         "files[%d].path '%s' is not a safe relative path",
                                         idx, path_item->valuestring);
                    ok = 0;
                } else if (strlen(path_item->valuestring) >= sizeof(files[idx].path)) {
                    planner_append_error(err, err_size, "files[%d].path exceeds %zu bytes",
                                         idx, sizeof(files[idx].path) - 1);
                    ok = 0;
                } else {
                    snprintf(files[idx].path, sizeof(files[idx].path), "%s",
                             path_item->valuestring);
                }

                if (!cJSON_IsString(resp_item) || !resp_item->valuestring) {
                    planner_append_error(err, err_size,
                                         "files[%d].responsibility must be a string", idx);
                    ok = 0;
                } else if (!planner_copy_sanitized_line(resp_item->valuestring,
                                                        files[idx].responsibility,
                                                        sizeof(files[idx].responsibility),
                                                        1)) {
                    planner_append_error(err, err_size,
                                         "files[%d].responsibility exceeds %zu bytes",
                                         idx, sizeof(files[idx].responsibility) - 1);
                    ok = 0;
                }
                idx++;
            }
            if (ok) {
                *out_count = idx;
            }
        }
    }

    char* style_copy = NULL;
    if (!cJSON_IsString(style_item) || !style_item->valuestring) {
        planner_append_error(err, err_size, "style_contract must be a string");
        ok = 0;
    } else {
        size_t style_len = strlen(style_item->valuestring);
        if (style_len == 0) {
            planner_append_error(err, err_size, "style_contract must not be empty");
            ok = 0;
        } else if (style_len > MAX_STYLE_BYTES) {
            planner_append_error(err, err_size, "style_contract exceeds %d bytes",
                                 MAX_STYLE_BYTES);
            ok = 0;
        } else {
            style_copy = malloc(style_len + 1);
            if (!style_copy) {
                planner_append_error(err, err_size, "out of memory copying style_contract");
                ok = 0;
            } else {
                memcpy(style_copy, style_item->valuestring, style_len + 1);
            }
        }
    }

    cJSON_Delete(root);

    if (!ok) {
        free(style_copy);
        *out_count = 0;
        *out_style = NULL;
        return 0;
    }

    *out_style = style_copy;
    return 1;
}

int parse_tasks_json(const char* json, Project* project, char* err, size_t err_size) {
    if (err && err_size > 0) err[0] = '\0';
    if (!json || !project) {
        planner_append_error(err, err_size, "invalid arguments to parse_tasks_json");
        return 0;
    }

    cJSON* root = cJSON_Parse(json);
    if (!root || !cJSON_IsObject(root)) {
        cJSON_Delete(root);
        planner_append_error(err, err_size, "tasks JSON must be a valid JSON object");
        return 0;
    }

    const cJSON* goals = cJSON_GetObjectItemCaseSensitive(root, "goals");
    if (!cJSON_IsArray(goals) || cJSON_GetArraySize(goals) == 0) {
        cJSON_Delete(root);
        planner_append_error(err, err_size, "goals must be a non-empty array");
        return 0;
    }

    /* Preserve project->name, objective, tech_stack, rules, style. */
    project->task_count = 0;
    memset(project->tasks, 0, sizeof(project->tasks));

    int ok = 1;
    int total_seen = 0;
    int goal_idx = 0;
    const cJSON* goal_item = NULL;

    cJSON_ArrayForEach(goal_item, goals) {
        if (!cJSON_IsObject(goal_item)) {
            planner_append_error(err, err_size, "goals[%d] must be an object", goal_idx);
            ok = 0;
            goal_idx++;
            continue;
        }

        const cJSON* gname_item = cJSON_GetObjectItemCaseSensitive(goal_item, "name");
        const cJSON* gtasks_item = cJSON_GetObjectItemCaseSensitive(goal_item, "tasks");
        char goal_name[sizeof(project->tasks[0].goal)] = "";

        if (!cJSON_IsString(gname_item) || !gname_item->valuestring ||
            gname_item->valuestring[0] == '\0') {
            planner_append_error(err, err_size, "goals[%d].name must be a non-empty string",
                                 goal_idx);
            ok = 0;
        } else if (!planner_copy_sanitized_line(gname_item->valuestring, goal_name,
                                                sizeof(goal_name), 1)) {
            planner_append_error(err, err_size, "goals[%d].name exceeds %zu bytes",
                                 goal_idx, sizeof(goal_name) - 1);
            ok = 0;
        }

        if (!cJSON_IsArray(gtasks_item)) {
            planner_append_error(err, err_size, "goals[%d].tasks must be an array", goal_idx);
            ok = 0;
            goal_idx++;
            continue;
        }

        const cJSON* task_item = NULL;
        cJSON_ArrayForEach(task_item, gtasks_item) {
            total_seen++;
            int task_num = total_seen;
            if (total_seen > MAX_TASKS) {
                if (total_seen == MAX_TASKS + 1) {
                    planner_append_error(err, err_size, "too many tasks (max %d)", MAX_TASKS);
                }
                ok = 0;
                continue;
            }

            Task* task = &project->tasks[project->task_count++];
            memset(task, 0, sizeof(*task));
            snprintf(task->goal, sizeof(task->goal), "%s", goal_name);

            if (!cJSON_IsObject(task_item)) {
                planner_append_error(err, err_size, "task %d: must be an object", task_num);
                ok = 0;
                continue;
            }

            const cJSON* desc_item = cJSON_GetObjectItemCaseSensitive(task_item, "description");
            const cJSON* kind_item = cJSON_GetObjectItemCaseSensitive(task_item, "kind");
            const cJSON* file_item = cJSON_GetObjectItemCaseSensitive(task_item, "file");
            const cJSON* reads_item = cJSON_GetObjectItemCaseSensitive(task_item, "reads");
            const cJSON* verify_item = cJSON_GetObjectItemCaseSensitive(task_item, "verify");
            const cJSON* run_item = cJSON_GetObjectItemCaseSensitive(task_item, "run");
            const cJSON* ui_item = cJSON_GetObjectItemCaseSensitive(task_item, "ui");

            if (!cJSON_IsString(desc_item) || !desc_item->valuestring) {
                planner_append_error(err, err_size, "task %d: description must be a string",
                                     task_num);
                ok = 0;
            } else {
                /* Preserve lengths > 300 (up to 511) so the validator catches them. */
                size_t dlen = strlen(desc_item->valuestring);
                if (dlen >= sizeof(task->description)) dlen = sizeof(task->description) - 1;
                memcpy(task->description, desc_item->valuestring, dlen);
                task->description[dlen] = '\0';
                planner_sanitize_single_line(task->description);
                char* trimmed = trim(task->description);
                if (trimmed != task->description) {
                    memmove(task->description, trimmed, strlen(trimmed) + 1);
                }
            }

            const char* kind = (cJSON_IsString(kind_item) && kind_item->valuestring)
                                   ? kind_item->valuestring
                                   : "";
            int is_file = strcmp(kind, "file") == 0;
            int is_run = strcmp(kind, "run") == 0;
            if (!is_file && !is_run) {
                planner_append_error(err, err_size,
                                     "task %d: kind must be \"file\" or \"run\"", task_num);
                ok = 0;
                continue;
            }

            const char* file_str = (cJSON_IsString(file_item) && file_item->valuestring)
                                       ? file_item->valuestring
                                       : NULL;
            const char* verify_str = (cJSON_IsString(verify_item) && verify_item->valuestring)
                                         ? verify_item->valuestring
                                         : NULL;
            const char* run_str = (cJSON_IsString(run_item) && run_item->valuestring)
                                      ? run_item->valuestring
                                      : NULL;

            if (!file_str) {
                planner_append_error(err, err_size, "task %d: file must be a string", task_num);
                ok = 0;
                file_str = "";
            }
            if (!verify_str) {
                planner_append_error(err, err_size, "task %d: verify must be a string", task_num);
                ok = 0;
                verify_str = "";
            }
            if (!run_str) {
                planner_append_error(err, err_size, "task %d: run must be a string", task_num);
                ok = 0;
                run_str = "";
            }

            if (is_file) {
                task->is_command = 0;
                if (run_str[0] != '\0') {
                    planner_append_error(err, err_size,
                                         "task %d: kind \"file\" must leave run empty",
                                         task_num);
                    ok = 0;
                }
                if (!planner_copy_sanitized_line(file_str, task->file, sizeof(task->file), 1)) {
                    planner_append_error(err, err_size, "task %d: file exceeds %zu bytes",
                                         task_num, sizeof(task->file) - 1);
                    ok = 0;
                }
                if (!planner_copy_sanitized_line(verify_str, task->verify,
                                                 sizeof(task->verify), 1)) {
                    planner_append_error(err, err_size, "task %d: verify exceeds %zu bytes",
                                         task_num, sizeof(task->verify) - 1);
                    ok = 0;
                }
                if (!planner_join_json_csv(reads_item, task->reads, sizeof(task->reads),
                                           "reads", task_num, err, err_size)) {
                    ok = 0;
                }
                if (!planner_join_json_csv(ui_item, task->ui, sizeof(task->ui),
                                           "ui", task_num, err, err_size)) {
                    ok = 0;
                }
            } else {
                task->is_command = 1;
                if (file_str[0] != '\0') {
                    planner_append_error(err, err_size,
                                         "task %d: kind \"run\" must leave file empty",
                                         task_num);
                    ok = 0;
                }
                if (verify_str[0] != '\0') {
                    planner_append_error(err, err_size,
                                         "task %d: kind \"run\" must leave verify empty",
                                         task_num);
                    ok = 0;
                }
                if (!planner_copy_sanitized_line(run_str, task->verify,
                                                 sizeof(task->verify), 1)) {
                    planner_append_error(err, err_size, "task %d: run exceeds %zu bytes",
                                         task_num, sizeof(task->verify) - 1);
                    ok = 0;
                }
            }
        }
        goal_idx++;
    }

    cJSON_Delete(root);

    if (project->task_count == 0) {
        planner_append_error(err, err_size, "no TASK found");
        return 0;
    }
    return ok;
}

int validate_generated_plan_collect_errors(const Project* project,
                                           char* errors, size_t errors_size) {
    if (errors && errors_size > 0) errors[0] = '\0';
    if (!project) {
        planner_append_error(errors, errors_size, "project is NULL");
        return 0;
    }

    int valid = 1;

    if (!is_valid_name(project->name)) {
        planner_append_error(errors, errors_size,
                             "PROJECT_NAME must use only letters, numbers, '_' and '-'");
        valid = 0;
    }
    if (project->objective[0] == '\0' || strlen(project->objective) > 1023) {
        planner_append_error(errors, errors_size,
                             "OBJECTIVE must be non-empty and within 1023 bytes");
        valid = 0;
    }
    if (project->tech_stack[0] == '\0' || strlen(project->tech_stack) > 511) {
        planner_append_error(errors, errors_size,
                             "TECH_STACK must be non-empty and within 511 bytes");
        valid = 0;
    }
    if (strlen(project->rules) > 1023) {
        planner_append_error(errors, errors_size, "RULES must be within 1023 bytes");
        valid = 0;
    }
    /* Ignore the single trailing newline appended by append_dynamic() on round-trip. */
    size_t style_len = project->style ? strlen(project->style) : 0;
    if (style_len > 0 && project->style[style_len - 1] == '\n') {
        style_len--;
    }
    if (style_len == 0 || style_len > MAX_STYLE_BYTES) {
        planner_append_error(errors, errors_size,
                             "STYLE must contain a shared contract within %d bytes",
                             MAX_STYLE_BYTES);
        valid = 0;
    }

    if (project->task_count <= 0) {
        planner_append_error(errors, errors_size, "no TASK found");
        return 0;
    }
    if (project->task_count > MAX_TASKS) {
        planner_append_error(errors, errors_size, "too many tasks (max %d)", MAX_TASKS);
        valid = 0;
    }

    int count = project->task_count < MAX_TASKS ? project->task_count : MAX_TASKS;
    for (int i = 0; i < count; i++) {
        const Task* task = &project->tasks[i];
        int task_num = i + 1;

        if (task->goal[0] == '\0') {
            planner_append_error(errors, errors_size, "task %d: GOAL is empty", task_num);
            valid = 0;
        }
        if (task->description[0] == '\0' || strlen(task->description) > 300) {
            planner_append_error(errors, errors_size,
                                 "task %d: description must be 1 to 300 bytes", task_num);
            valid = 0;
        }

        if (task->is_command) {
            if (task->file[0] != '\0') {
                planner_append_error(errors, errors_size,
                                     "task %d: RUN task must not set FILE", task_num);
                valid = 0;
            }
            if (task->verify[0] == '\0') {
                planner_append_error(errors, errors_size,
                                     "task %d: RUN command is empty", task_num);
                valid = 0;
            }
            continue;
        }

        if (!is_safe_relative_path(task->file)) {
            planner_append_error(errors, errors_size,
                                 "task %d: FILE must be a safe relative path inside the project",
                                 task_num);
            valid = 0;
        }

        if (task->reads[0] != '\0') {
            char list[sizeof(task->reads)];
            snprintf(list, sizeof(list), "%s", task->reads);
            for (char* path = strtok(list, ","); path; path = strtok(NULL, ",")) {
                path = trim(path);
                if (!is_safe_relative_path(path)) {
                    planner_append_error(errors, errors_size,
                                         "task %d: READS entry '%s' must be a safe relative path",
                                         task_num, path);
                    valid = 0;
                    continue;
                }
                int found = 0;
                for (int prev = 0; prev < i; prev++) {
                    if (!project->tasks[prev].is_command &&
                        strcmp(project->tasks[prev].file, path) == 0) {
                        found = 1;
                        break;
                    }
                }
                if (!found) {
                    planner_append_error(errors, errors_size,
                                         "task %d: READS entry '%s' must name a FILE output from an earlier task",
                                         task_num, path);
                    valid = 0;
                }
            }
        }

        if (!valid_ui_list(task->ui)) {
            planner_append_error(errors, errors_size,
                                 "task %d: UI must list file names that exist in %s",
                                 task_num, UI_TEMPLATES_DIR);
            valid = 0;
        }
    }

    if (project->task_count <= MAX_TASKS &&
        !project->tasks[project->task_count - 1].is_command) {
        planner_append_error(errors, errors_size,
                             "plan must end with a RUN task that checks the integrated project");
        valid = 0;
    }

    return valid;
}

char* compile_project_to_template(const Project* project) {
    if (!project) return NULL;

    char* buf = NULL;
    size_t len = 0;
    size_t cap = 0;

    if (!planner_buf_append_str(&buf, &len, &cap, "PROJECT_NAME: ") ||
        !planner_buf_append_str(&buf, &len, &cap, project->name) ||
        !planner_buf_append_str(&buf, &len, &cap, "\n")) {
        free(buf);
        return NULL;
    }

    if (!planner_buf_append_field_lines(&buf, &len, &cap, "OBJECTIVE", project->objective) ||
        !planner_buf_append_field_lines(&buf, &len, &cap, "TECH_STACK", project->tech_stack) ||
        !planner_buf_append_field_lines(&buf, &len, &cap, "RULES", project->rules)) {
        free(buf);
        return NULL;
    }

    if (project->style && project->style[0] != '\0') {
        if (!planner_buf_append_str(&buf, &len, &cap, "STYLE:\n")) {
            free(buf);
            return NULL;
        }

        const char* cursor = project->style;
        while (*cursor) {
            const char* nl = strchr(cursor, '\n');
            size_t line_len = nl ? (size_t)(nl - cursor) : strlen(cursor);
            size_t emit_len = line_len;
            while (emit_len > 0 && cursor[emit_len - 1] == '\r') emit_len--;

            if (planner_is_end_style_line(cursor, emit_len)) {
                if (!planner_buf_append_str(&buf, &len, &cap, "# ")) {
                    free(buf);
                    return NULL;
                }
            }
            if (!planner_buf_append(&buf, &len, &cap, cursor, emit_len) ||
                !planner_buf_append(&buf, &len, &cap, "\n", 1)) {
                free(buf);
                return NULL;
            }
            cursor += line_len;
            if (nl) cursor++;
        }

        if (!planner_buf_append_str(&buf, &len, &cap, "END_STYLE\n")) {
            free(buf);
            return NULL;
        }
    }

    const char* last_goal = NULL;
    int count = project->task_count < MAX_TASKS ? project->task_count : MAX_TASKS;
    for (int i = 0; i < count; i++) {
        const Task* task = &project->tasks[i];
        if (!last_goal || strcmp(task->goal, last_goal) != 0) {
            if (!planner_buf_append_str(&buf, &len, &cap, "\nGOAL: ") ||
                !planner_buf_append_str(&buf, &len, &cap, task->goal) ||
                !planner_buf_append_str(&buf, &len, &cap, "\n")) {
                free(buf);
                return NULL;
            }
            last_goal = task->goal;
        }

        if (!planner_buf_append_str(&buf, &len, &cap, "TASK: ") ||
            !planner_buf_append_str(&buf, &len, &cap, task->description) ||
            !planner_buf_append_str(&buf, &len, &cap, "\n")) {
            free(buf);
            return NULL;
        }

        if (task->is_command) {
            if (!planner_buf_append_str(&buf, &len, &cap, "RUN: ") ||
                !planner_buf_append_str(&buf, &len, &cap, task->verify) ||
                !planner_buf_append_str(&buf, &len, &cap, "\n")) {
                free(buf);
                return NULL;
            }
        } else {
            if (!planner_buf_append_str(&buf, &len, &cap, "FILE: ") ||
                !planner_buf_append_str(&buf, &len, &cap, task->file) ||
                !planner_buf_append_str(&buf, &len, &cap, "\n")) {
                free(buf);
                return NULL;
            }
            if (task->reads[0] != '\0') {
                if (!planner_buf_append_str(&buf, &len, &cap, "READS: ") ||
                    !planner_buf_append_str(&buf, &len, &cap, task->reads) ||
                    !planner_buf_append_str(&buf, &len, &cap, "\n")) {
                    free(buf);
                    return NULL;
                }
            }
            if (task->verify[0] != '\0') {
                if (!planner_buf_append_str(&buf, &len, &cap, "VERIFY: ") ||
                    !planner_buf_append_str(&buf, &len, &cap, task->verify) ||
                    !planner_buf_append_str(&buf, &len, &cap, "\n")) {
                    free(buf);
                    return NULL;
                }
            }
            if (task->ui[0] != '\0') {
                if (!planner_buf_append_str(&buf, &len, &cap, "UI: ") ||
                    !planner_buf_append_str(&buf, &len, &cap, task->ui) ||
                    !planner_buf_append_str(&buf, &len, &cap, "\n")) {
                    free(buf);
                    return NULL;
                }
            }
        }
    }

    return buf;
}

#endif
