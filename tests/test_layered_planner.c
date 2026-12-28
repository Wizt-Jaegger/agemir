#define _POSIX_C_SOURCE 200809L

#include "../projectLibraries/generator.h"
#include "../projectLibraries/planner_schemas.h"
#include "../projectLibraries/project.h"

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

static char *make_temp_dir(char *tmpl) {
    char *dir = mkdtemp(tmpl);
    CHECK(dir != NULL);
    return dir;
}

static void write_file_bytes(const char *path, const char *content) {
    FILE *f = fopen(path, "wb");
    CHECK(f != NULL);
    size_t len = strlen(content);
    if (len > 0) {
        CHECK(fwrite(content, 1, len, f) == len);
    }
    CHECK(fclose(f) == 0);
}

static char *setup_resource_fixture(char *tmpl, char *saved_env, size_t saved_size,
                                    int *had_env) {
    const char *prev = getenv("AGEMIR_RESOURCE_DIR");
    if (prev) {
        *had_env = 1;
        CHECK(strlen(prev) < saved_size);
        strcpy(saved_env, prev);
    } else {
        *had_env = 0;
        saved_env[0] = '\0';
    }

    char *dir = make_temp_dir(tmpl);
    char ui_dir[512];
    int n = snprintf(ui_dir, sizeof(ui_dir), "%s/UI_templates_Agents", dir);
    CHECK(n > 0 && (size_t)n < sizeof(ui_dir));
    CHECK(mkdir(ui_dir, 0755) == 0);

    char navbar[640];
    n = snprintf(navbar, sizeof(navbar), "%s/navbar.md", ui_dir);
    CHECK(n > 0 && (size_t)n < sizeof(navbar));
    write_file_bytes(navbar, "# Navbar\n");

    CHECK(setenv("AGEMIR_RESOURCE_DIR", dir, 1) == 0);
    return dir;
}

static void teardown_resource_fixture(const char *dir, const char *saved_env,
                                      int had_env) {
    if (had_env) {
        CHECK(setenv("AGEMIR_RESOURCE_DIR", saved_env, 1) == 0);
    } else {
        CHECK(unsetenv("AGEMIR_RESOURCE_DIR") == 0);
    }

    char path[640];
    int n = snprintf(path, sizeof(path), "%s/UI_templates_Agents/navbar.md", dir);
    CHECK(n > 0 && (size_t)n < sizeof(path));
    CHECK(unlink(path) == 0);

    n = snprintf(path, sizeof(path), "%s/UI_templates_Agents", dir);
    CHECK(n > 0 && (size_t)n < sizeof(path));
    CHECK(rmdir(path) == 0);

    CHECK(rmdir(dir) == 0);
}

static void assert_strict_schema_node(const cJSON *node, const char *schema_name) {
    CHECK(cJSON_IsObject(node));

    /* Draft-07 subset: disallow $defs, oneOf, anyOf */
    CHECK(cJSON_GetObjectItemCaseSensitive(node, "$defs") == NULL);
    CHECK(cJSON_GetObjectItemCaseSensitive(node, "oneOf") == NULL);
    CHECK(cJSON_GetObjectItemCaseSensitive(node, "anyOf") == NULL);

    const cJSON *type = cJSON_GetObjectItemCaseSensitive(node, "type");
    if (cJSON_IsString(type) && strcmp(type->valuestring, "object") == 0) {
        const cJSON *additional =
            cJSON_GetObjectItemCaseSensitive(node, "additionalProperties");
        if (!cJSON_IsFalse(additional)) {
            fprintf(stderr, "schema %s object missing additionalProperties: false\n",
                    schema_name);
            abort();
        }

        const cJSON *props = cJSON_GetObjectItemCaseSensitive(node, "properties");
        const cJSON *required = cJSON_GetObjectItemCaseSensitive(node, "required");
        CHECK(cJSON_IsObject(props));
        CHECK(cJSON_IsArray(required));

        int prop_count = 0;
        const cJSON *prop = NULL;
        cJSON_ArrayForEach(prop, props) {
            prop_count++;
            int found = 0;
            const cJSON *req = NULL;
            cJSON_ArrayForEach(req, required) {
                if (cJSON_IsString(req) && strcmp(req->valuestring, prop->string) == 0) {
                    found = 1;
                    break;
                }
            }
            if (!found) {
                fprintf(stderr, "schema %s property '%s' missing from required\n",
                        schema_name, prop->string);
                abort();
            }
            assert_strict_schema_node(prop, schema_name);
        }

        int req_count = cJSON_GetArraySize(required);
        CHECK(req_count == prop_count);
    } else if (cJSON_IsString(type) && strcmp(type->valuestring, "array") == 0) {
        const cJSON *items = cJSON_GetObjectItemCaseSensitive(node, "items");
        CHECK(cJSON_IsObject(items));
        assert_strict_schema_node(items, schema_name);
    }
}

static void test_schemas_are_valid_json_with_strict_fields(void) {
    struct {
        const char *name;
        const char *json;
    } schemas[] = {
        {"AGEMIR_SPEC_SCHEMA", AGEMIR_SPEC_SCHEMA},
        {"AGEMIR_ARCHITECTURE_SCHEMA", AGEMIR_ARCHITECTURE_SCHEMA},
        {"AGEMIR_TASKS_SCHEMA", AGEMIR_TASKS_SCHEMA},
        {"AGEMIR_EDIT_OR_FULL_SCHEMA", AGEMIR_EDIT_OR_FULL_SCHEMA},
    };

    for (size_t i = 0; i < sizeof(schemas) / sizeof(schemas[0]); i++) {
        cJSON *parsed = cJSON_Parse(schemas[i].json);
        if (!parsed) {
            fprintf(stderr, "failed to parse %s\n", schemas[i].name);
            abort();
        }
        assert_strict_schema_node(parsed, schemas[i].name);
        cJSON_Delete(parsed);
    }

    /* Spot-check key names and enums match contract */
    cJSON *spec = cJSON_Parse(AGEMIR_SPEC_SCHEMA);
    cJSON *spec_props = cJSON_GetObjectItemCaseSensitive(spec, "properties");
    CHECK(cJSON_GetObjectItemCaseSensitive(spec_props, "project_name") != NULL);
    CHECK(cJSON_GetObjectItemCaseSensitive(spec_props, "objectives") != NULL);
    CHECK(cJSON_GetObjectItemCaseSensitive(spec_props, "tech_stack") != NULL);
    CHECK(cJSON_GetObjectItemCaseSensitive(spec_props, "rules") != NULL);
    CHECK(cJSON_GetObjectItemCaseSensitive(spec_props, "is_graphical") != NULL);
    cJSON_Delete(spec);

    cJSON *arch = cJSON_Parse(AGEMIR_ARCHITECTURE_SCHEMA);
    cJSON *arch_props = cJSON_GetObjectItemCaseSensitive(arch, "properties");
    CHECK(cJSON_GetObjectItemCaseSensitive(arch_props, "files") != NULL);
    CHECK(cJSON_GetObjectItemCaseSensitive(arch_props, "style_contract") != NULL);
    cJSON_Delete(arch);

    cJSON *tasks = cJSON_Parse(AGEMIR_TASKS_SCHEMA);
    cJSON *goals = cJSON_GetObjectItemCaseSensitive(
        cJSON_GetObjectItemCaseSensitive(tasks, "properties"), "goals");
    cJSON *goal_items = cJSON_GetObjectItemCaseSensitive(goals, "items");
    cJSON *goal_props = cJSON_GetObjectItemCaseSensitive(goal_items, "properties");
    cJSON *task_items = cJSON_GetObjectItemCaseSensitive(
        cJSON_GetObjectItemCaseSensitive(goal_props, "tasks"), "items");
    cJSON *task_props = cJSON_GetObjectItemCaseSensitive(task_items, "properties");
    cJSON *kind_enum = cJSON_GetObjectItemCaseSensitive(
        cJSON_GetObjectItemCaseSensitive(task_props, "kind"), "enum");
    CHECK(cJSON_IsArray(kind_enum));
    CHECK(cJSON_GetArraySize(kind_enum) == 2);
    CHECK(cJSON_GetObjectItemCaseSensitive(task_props, "description") != NULL);
    CHECK(cJSON_GetObjectItemCaseSensitive(task_props, "file") != NULL);
    CHECK(cJSON_GetObjectItemCaseSensitive(task_props, "reads") != NULL);
    CHECK(cJSON_GetObjectItemCaseSensitive(task_props, "verify") != NULL);
    CHECK(cJSON_GetObjectItemCaseSensitive(task_props, "run") != NULL);
    CHECK(cJSON_GetObjectItemCaseSensitive(task_props, "ui") != NULL);
    cJSON_Delete(tasks);

    cJSON *eof = cJSON_Parse(AGEMIR_EDIT_OR_FULL_SCHEMA);
    cJSON *eof_props = cJSON_GetObjectItemCaseSensitive(eof, "properties");
    cJSON *mode_enum = cJSON_GetObjectItemCaseSensitive(
        cJSON_GetObjectItemCaseSensitive(eof_props, "mode"), "enum");
    CHECK(cJSON_IsArray(mode_enum));
    CHECK(cJSON_GetArraySize(mode_enum) == 2);
    CHECK(cJSON_GetObjectItemCaseSensitive(eof_props, "edits") != NULL);
    CHECK(cJSON_GetObjectItemCaseSensitive(eof_props, "content") != NULL);
    cJSON_Delete(eof);
}

static void test_validate_collects_all_errors(void) {
    char tmpl[] = "/tmp/agemir-planner-res-XXXXXX";
    char saved_env[512];
    int had_env = 0;
    char *res_dir = setup_resource_fixture(tmpl, saved_env, sizeof(saved_env), &had_env);

    Project *p = calloc(1, sizeof(Project));
    CHECK(p != NULL);
    strcpy(p->name, "demo_app");
    p->objective[0] = '\0'; /* Fault 1: missing objective */
    strcpy(p->tech_stack, "C11");
    strcpy(p->rules, "No warnings");
    p->style = strdup("contract\n");
    CHECK(p->style != NULL);

    p->task_count = 2;

    /* Task 1: forward READS + bad UI + description > 300 bytes */
    strcpy(p->tasks[0].goal, "Core");
    memset(p->tasks[0].description, 'x', 305);
    p->tasks[0].description[305] = '\0'; /* Fault 2: > 300 bytes */
    strcpy(p->tasks[0].file, "src/a.c");
    strcpy(p->tasks[0].reads, "src/b.c"); /* Fault 3: forward READS */
    strcpy(p->tasks[0].verify, "cc -c src/a.c");
    strcpy(p->tasks[0].ui, "nonexistent.md"); /* Fault 4: bad UI */
    p->tasks[0].is_command = 0;

    /* Task 2: FILE task (not RUN) -> Fault 5: missing final RUN */
    strcpy(p->tasks[1].goal, "Core");
    strcpy(p->tasks[1].description, "Create b module");
    strcpy(p->tasks[1].file, "src/b.c");
    p->tasks[1].is_command = 0;

    char errors[4096];
    int ok = validate_generated_plan_collect_errors(p, errors, sizeof(errors));
    CHECK(ok == 0);
    CHECK(strstr(errors, "OBJECTIVE") != NULL);
    CHECK(strstr(errors, "300") != NULL);
    CHECK(strstr(errors, "READS") != NULL);
    CHECK(strstr(errors, "UI") != NULL);
    CHECK(strstr(errors, "RUN") != NULL);

    /* Now fix every fault and verify validator passes */
    strcpy(p->objective, "Build demo app");
    strcpy(p->tasks[0].description, "Create a module");
    p->tasks[0].reads[0] = '\0';
    strcpy(p->tasks[0].ui, "navbar.md");
    p->task_count = 3;
    strcpy(p->tasks[2].goal, "Verify");
    strcpy(p->tasks[2].description, "Run end-to-end check");
    strcpy(p->tasks[2].verify, "echo ok");
    p->tasks[2].is_command = 1;

    errors[0] = 'Z';
    ok = validate_generated_plan_collect_errors(p, errors, sizeof(errors));
    CHECK(ok == 1);
    CHECK(errors[0] == '\0');

    free(p->style);
    free(p);
    teardown_resource_fixture(res_dir, saved_env, had_env);
}

static void test_parse_stage_jsons_and_style_limit(void) {
    ProjectSpec spec;
    char err[2048];

    /* Forced name overrides JSON project_name */
    const char *good_spec =
        "{"
        "\"project_name\":\"wrong_name\","
        "\"objectives\":[\"1. Build CLI\",\"2. Add tests\"],"
        "\"tech_stack\":[\"C11\",\"POSIX\"],"
        "\"rules\":[\"No external deps\"],"
        "\"is_graphical\":true"
        "}";
    CHECK(parse_spec_json(good_spec, "real_name", &spec, err, sizeof(err)) == 1);
    CHECK(strcmp(spec.project_name, "real_name") == 0);
    CHECK(strcmp(spec.objective, "1. Build CLI\n2. Add tests") == 0);
    CHECK(strcmp(spec.tech_stack, "C11\nPOSIX") == 0);
    CHECK(strcmp(spec.rules, "No external deps") == 0);
    CHECK(spec.is_graphical == 1);

    /* Objective overflow > 1023 bytes */
    char long_obj[1100];
    memset(long_obj, 'o', 1024);
    long_obj[1024] = '\0';
    char overflow_spec[1400];
    snprintf(overflow_spec, sizeof(overflow_spec),
             "{\"project_name\":\"x\",\"objectives\":[\"%s\"],"
             "\"tech_stack\":[\"C\"],\"rules\":[],\"is_graphical\":false}",
             long_obj);
    CHECK(parse_spec_json(overflow_spec, "ok_name", &spec, err, sizeof(err)) == 0);

    /* Invalid forced name rejected */
    CHECK(parse_spec_json(good_spec, "bad name!", &spec, err, sizeof(err)) == 0);

    /* Valid architecture JSON */
    PlannedFile files[8];
    int file_count = 0;
    char *style = NULL;
    const char *good_arch =
        "{"
        "\"files\":[{\"path\":\"src/main.c\",\"responsibility\":\"entry\"}],"
        "\"style_contract\":\"Use C11 and clean headers.\""
        "}";
    CHECK(parse_architecture_json(good_arch, files, 8, &file_count, &style,
                                  err, sizeof(err)) == 1);
    CHECK(file_count == 1);
    CHECK(strcmp(files[0].path, "src/main.c") == 0);
    CHECK(strcmp(files[0].responsibility, "entry") == 0);
    CHECK(style != NULL);
    CHECK(strcmp(style, "Use C11 and clean headers.") == 0);
    free(style);
    style = NULL;

    /* Unsafe path rejected */
    const char *bad_path_arch =
        "{"
        "\"files\":[{\"path\":\"../x\",\"responsibility\":\"escape\"}],"
        "\"style_contract\":\"ok\""
        "}";
    CHECK(parse_architecture_json(bad_path_arch, files, 8, &file_count, &style,
                                  err, sizeof(err)) == 0);
    CHECK(style == NULL);

    /* style_contract of exact MAX_STYLE_BYTES (8192) accepted, 8193 rejected */
    char exact_style[MAX_STYLE_BYTES + 1];
    memset(exact_style, 's', MAX_STYLE_BYTES);
    exact_style[MAX_STYLE_BYTES] = '\0';
    size_t arch_buf_size = MAX_STYLE_BYTES + 256;
    char *arch_buf = malloc(arch_buf_size);
    CHECK(arch_buf != NULL);
    snprintf(arch_buf, arch_buf_size,
             "{\"files\":[{\"path\":\"a.c\",\"responsibility\":\"a\"}],"
             "\"style_contract\":\"%s\"}",
             exact_style);
    CHECK(parse_architecture_json(arch_buf, files, 8, &file_count, &style,
                                  err, sizeof(err)) == 1);
    CHECK(style != NULL && strlen(style) == MAX_STYLE_BYTES);
    free(style);
    style = NULL;

    char over_style[MAX_STYLE_BYTES + 2];
    memset(over_style, 's', MAX_STYLE_BYTES + 1);
    over_style[MAX_STYLE_BYTES + 1] = '\0';
    snprintf(arch_buf, arch_buf_size,
             "{\"files\":[{\"path\":\"a.c\",\"responsibility\":\"a\"}],"
             "\"style_contract\":\"%s\"}",
             over_style);
    CHECK(parse_architecture_json(arch_buf, files, 8, &file_count, &style,
                                  err, sizeof(err)) == 0);
    CHECK(style == NULL);
    free(arch_buf);

    /* Tasks JSON: valid parse preserves header fields */
    Project *proj = calloc(1, sizeof(Project));
    CHECK(proj != NULL);
    strcpy(proj->name, "real_name");
    strcpy(proj->objective, "1. Build CLI");
    strcpy(proj->tech_stack, "C11");
    strcpy(proj->rules, "Strict warnings");
    proj->style = strdup("contract\n");

    const char *good_tasks =
        "{"
        "\"goals\":[{"
        "\"name\":\"Build\","
        "\"tasks\":["
        "{\"description\":\"Write header\",\"kind\":\"file\",\"file\":\"include/a.h\","
        "\"reads\":[],\"verify\":\"test -f include/a.h\",\"run\":\"\",\"ui\":[]},"
        "{\"description\":\"Write source\",\"kind\":\"file\",\"file\":\"src/a.c\","
        "\"reads\":[\"include/a.h\"],\"verify\":\"cc -Iinclude -c src/a.c\","
        "\"run\":\"\",\"ui\":[\"navbar.md\"]},"
        "{\"description\":\"Run checks\",\"kind\":\"run\",\"file\":\"\","
        "\"reads\":[],\"verify\":\"\",\"run\":\"echo ok\",\"ui\":[]}"
        "]"
        "}]"
        "}";
    CHECK(parse_tasks_json(good_tasks, proj, err, sizeof(err)) == 1);
    CHECK(strcmp(proj->name, "real_name") == 0);
    CHECK(proj->task_count == 3);
    CHECK(strcmp(proj->tasks[1].reads, "include/a.h") == 0);
    CHECK(strcmp(proj->tasks[1].ui, "navbar.md") == 0);
    CHECK(proj->tasks[2].is_command == 1);
    CHECK(strcmp(proj->tasks[2].verify, "echo ok") == 0);

    /* Tasks JSON: semantic kind mismatch collects all errors */
    const char *bad_tasks =
        "{"
        "\"goals\":[{"
        "\"name\":\"Bad\","
        "\"tasks\":["
        "{\"description\":\"File with run\",\"kind\":\"file\",\"file\":\"a.c\","
        "\"reads\":[],\"verify\":\"\",\"run\":\"echo bad\",\"ui\":[]},"
        "{\"description\":\"Run with file\",\"kind\":\"run\",\"file\":\"b.c\","
        "\"reads\":[],\"verify\":\"bad\",\"run\":\"echo ok\",\"ui\":[]}"
        "]"
        "}]"
        "}";
    CHECK(parse_tasks_json(bad_tasks, proj, err, sizeof(err)) == 0);
    CHECK(strstr(err, "task 1") != NULL);
    CHECK(strstr(err, "task 2") != NULL);

    free(proj->style);
    free(proj);
}

static void test_compile_template_round_trips_parse_template(void) {
    char tmpl[] = "/tmp/agemir-planner-rt-XXXXXX";
    char saved_env[512];
    int had_env = 0;
    char *res_dir = setup_resource_fixture(tmpl, saved_env, sizeof(saved_env), &had_env);

    Project *orig = calloc(1, sizeof(Project));
    CHECK(orig != NULL);
    strcpy(orig->name, "roundtrip_app");
    strcpy(orig->objective, "1. Build page\n2. Verify output");
    strcpy(orig->tech_stack, "HTML\nCSS");
    strcpy(orig->rules, "Semantic HTML\nNo inline JS");
    orig->style = strdup(
        "# Style Contract\n"
        "\n"
        "  color: #112233;\n"
        "  entry: index.html\n");
    CHECK(orig->style != NULL);

    orig->task_count = 3;
    strcpy(orig->tasks[0].goal, "Assets");
    strcpy(orig->tasks[0].description, "Create stylesheet");
    strcpy(orig->tasks[0].file, "css/style.css");
    strcpy(orig->tasks[0].verify, "test -s css/style.css");
    orig->tasks[0].is_command = 0;

    strcpy(orig->tasks[1].goal, "UI");
    strcpy(orig->tasks[1].description, "Create main page with navbar");
    strcpy(orig->tasks[1].file, "index.html");
    strcpy(orig->tasks[1].reads, "css/style.css");
    strcpy(orig->tasks[1].verify, "grep -q navbar index.html");
    strcpy(orig->tasks[1].ui, "navbar.md");
    orig->tasks[1].is_command = 0;

    strcpy(orig->tasks[2].goal, "Check");
    strcpy(orig->tasks[2].description, "Verify rendered assets exist");
    strcpy(orig->tasks[2].verify, "test -f index.html && test -f css/style.css");
    orig->tasks[2].is_command = 1;

    char *compiled = compile_project_to_template(orig);
    CHECK(compiled != NULL);

    char tpl_path[512];
    int n = snprintf(tpl_path, sizeof(tpl_path), "%s/template.txt", res_dir);
    CHECK(n > 0 && (size_t)n < sizeof(tpl_path));
    write_file_bytes(tpl_path, compiled);
    free(compiled);

    Project *parsed = calloc(1, sizeof(Project));
    CHECK(parsed != NULL);
    char err[2048] = "";
    int ok = parse_template(tpl_path, parsed, err, sizeof(err));
    if (!ok) {
        fprintf(stderr, "parse_template failed: %s\n", err);
        abort();
    }

    CHECK(strcmp(parsed->name, orig->name) == 0);
    CHECK(strcmp(parsed->objective, orig->objective) == 0);
    CHECK(strcmp(parsed->tech_stack, orig->tech_stack) == 0);
    CHECK(strcmp(parsed->rules, orig->rules) == 0);
    CHECK(parsed->style != NULL);
    CHECK(strcmp(parsed->style, orig->style) == 0);
    CHECK(parsed->task_count == orig->task_count);

    for (int i = 0; i < orig->task_count; i++) {
        CHECK(strcmp(parsed->tasks[i].goal, orig->tasks[i].goal) == 0);
        CHECK(strcmp(parsed->tasks[i].description, orig->tasks[i].description) == 0);
        CHECK(strcmp(parsed->tasks[i].file, orig->tasks[i].file) == 0);
        CHECK(strcmp(parsed->tasks[i].reads, orig->tasks[i].reads) == 0);
        CHECK(strcmp(parsed->tasks[i].verify, orig->tasks[i].verify) == 0);
        CHECK(strcmp(parsed->tasks[i].ui, orig->tasks[i].ui) == 0);
        CHECK(parsed->tasks[i].is_command == orig->tasks[i].is_command);
    }

    CHECK(validate_generated_plan_collect_errors(parsed, err, sizeof(err)) == 1);

    CHECK(unlink(tpl_path) == 0);
    free(orig->style);
    free(orig);
    free(parsed->style);
    free(parsed);
    teardown_resource_fixture(res_dir, saved_env, had_env);
}

static void test_parse_template_round_trips_max_style_line(void) {
    char tmpl[] = "/tmp/agemir-planner-style8k-XXXXXX";
    char saved_env[512];
    int had_env = 0;
    char *res_dir = setup_resource_fixture(tmpl, saved_env, sizeof(saved_env), &had_env);

    Project *orig = calloc(1, sizeof(Project));
    CHECK(orig != NULL);
    strcpy(orig->name, "long_style_app");
    strcpy(orig->objective, "Verify 8192-byte single-line style round-trip");
    strcpy(orig->tech_stack, "C11");
    strcpy(orig->rules, "Preserve long style lines");

    orig->style = malloc(MAX_STYLE_BYTES + 1u);
    CHECK(orig->style != NULL);
    memset(orig->style, 's', MAX_STYLE_BYTES);
    orig->style[MAX_STYLE_BYTES] = '\0';

    orig->task_count = 1;
    strcpy(orig->tasks[0].goal, "Verify");
    strcpy(orig->tasks[0].description, "Run smoke check");
    strcpy(orig->tasks[0].verify, "echo ok");
    orig->tasks[0].is_command = 1;

    char *compiled = compile_project_to_template(orig);
    CHECK(compiled != NULL);

    char tpl_path[512];
    int n = snprintf(tpl_path, sizeof(tpl_path), "%s/long_style_template.txt", res_dir);
    CHECK(n > 0 && (size_t)n < sizeof(tpl_path));
    write_file_bytes(tpl_path, compiled);
    free(compiled);

    Project *parsed = calloc(1, sizeof(Project));
    CHECK(parsed != NULL);
    char err[2048] = "";
    int ok = parse_template(tpl_path, parsed, err, sizeof(err));
    if (!ok) {
        fprintf(stderr, "parse_template failed on 8192-byte style: %s\n", err);
        abort();
    }

    CHECK(parsed->style != NULL);
    size_t parsed_len = strlen(parsed->style);
    CHECK(parsed_len == MAX_STYLE_BYTES + 1u);
    CHECK(parsed->style[MAX_STYLE_BYTES] == '\n');
    CHECK(memcmp(parsed->style, orig->style, MAX_STYLE_BYTES) == 0);
    CHECK(strchr(parsed->style, '\n') == parsed->style + MAX_STYLE_BYTES);

    int valid = validate_generated_plan_collect_errors(parsed, err, sizeof(err));
    if (!valid) {
        fprintf(stderr, "validate_generated_plan_collect_errors failed on 8192-byte style: %s\n", err);
        abort();
    }

    CHECK(unlink(tpl_path) == 0);
    free(orig->style);
    free(orig);
    free(parsed->style);
    free(parsed);
    teardown_resource_fixture(res_dir, saved_env, had_env);
}

static int remove_tree(const char *path) {
    struct stat st;
    if (lstat(path, &st) != 0) return 0;
    if (!S_ISDIR(st.st_mode)) {
        return unlink(path);
    }
    DIR *dir = opendir(path);
    if (!dir) return -1;
    struct dirent *entry;
    while ((entry = readdir(dir)) != NULL) {
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) {
            continue;
        }
        char child[1024];
        int n = snprintf(child, sizeof(child), "%s/%s", path, entry->d_name);
        CHECK(n > 0 && (size_t)n < sizeof(child));
        CHECK(remove_tree(child) == 0);
    }
    closedir(dir);
    return rmdir(path);
}

static char *read_file_all(const char *path) {
    FILE *f = fopen(path, "rb");
    CHECK(f != NULL);
    CHECK(fseek(f, 0, SEEK_END) == 0);
    long sz = ftell(f);
    CHECK(sz >= 0);
    CHECK(fseek(f, 0, SEEK_SET) == 0);
    char *buf = malloc((size_t)sz + 1u);
    CHECK(buf != NULL);
    if (sz > 0) {
        CHECK(fread(buf, 1, (size_t)sz, f) == (size_t)sz);
    }
    buf[sz] = '\0';
    CHECK(fclose(f) == 0);
    return buf;
}

static char *wrap_provider_response(ProviderKind kind, const char *text) {
    cJSON *root = cJSON_CreateObject();
    CHECK(root != NULL);
    if (kind == PROVIDER_OLLAMA) {
        cJSON *msg = cJSON_AddObjectToObject(root, "message");
        CHECK(msg != NULL);
        cJSON_AddStringToObject(msg, "role", "assistant");
        cJSON_AddStringToObject(msg, "content", text);
        cJSON_AddBoolToObject(root, "done", 1);
    } else if (kind == PROVIDER_GEMINI) {
        cJSON *steps = cJSON_AddArrayToObject(root, "steps");
        cJSON *step = cJSON_CreateObject();
        cJSON *content = cJSON_AddArrayToObject(step, "content");
        cJSON *part = cJSON_CreateObject();
        CHECK(steps && step && content && part);
        cJSON_AddStringToObject(step, "type", "model_output");
        cJSON_AddStringToObject(part, "type", "text");
        cJSON_AddStringToObject(part, "text", text);
        cJSON_AddItemToArray(content, part);
        cJSON_AddItemToArray(steps, step);
    } else {
        cJSON_Delete(root);
        CHECK(0 && "unsupported mock provider kind");
    }
    char *out = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    CHECK(out != NULL);
    return out;
}

#define MAX_MOCK_CALLS 16

typedef struct MockPlannerCtx {
    ProviderKind kind;
    const char *replies[MAX_MOCK_CALLS];
    int reply_count;
    int next_reply;
    int unload_count;
    int call_count;
    char *prompts[MAX_MOCK_CALLS];
    cJSON *schemas[MAX_MOCK_CALLS];
    char *keep_alives[MAX_MOCK_CALLS];
} MockPlannerCtx;

static void mock_ctx_free(MockPlannerCtx *ctx) {
    for (int i = 0; i < MAX_MOCK_CALLS; i++) {
        free(ctx->prompts[i]);
        ctx->prompts[i] = NULL;
        cJSON_Delete(ctx->schemas[i]);
        ctx->schemas[i] = NULL;
        free(ctx->keep_alives[i]);
        ctx->keep_alives[i] = NULL;
    }
}

static int mock_planner_transport(const char *method,
                                  const char *url,
                                  const char *const *headers,
                                  size_t header_count,
                                  const char *body,
                                  long timeout_seconds,
                                  long *out_http_status,
                                  char **out_body,
                                  char *out_error,
                                  size_t error_size,
                                  void *user_ctx) {
    (void)method;
    (void)url;
    (void)headers;
    (void)header_count;
    (void)timeout_seconds;
    (void)out_error;
    (void)error_size;

    MockPlannerCtx *ctx = (MockPlannerCtx *)user_ctx;
    CHECK(ctx != NULL && body != NULL);

    cJSON *req = cJSON_Parse(body);
    CHECK(req != NULL);

    const cJSON *messages = cJSON_GetObjectItemCaseSensitive(req, "messages");
    const cJSON *keep_alive = cJSON_GetObjectItemCaseSensitive(req, "keep_alive");
    if (ctx->kind == PROVIDER_OLLAMA &&
        cJSON_IsArray(messages) && cJSON_GetArraySize(messages) == 0 &&
        cJSON_IsNumber(keep_alive) && keep_alive->valueint == 0) {
        ctx->unload_count++;
        cJSON_Delete(req);
        *out_http_status = 200;
        *out_body = strdup("{\"done\":true}");
        CHECK(*out_body != NULL);
        return 0;
    }

    CHECK(ctx->call_count < MAX_MOCK_CALLS);
    int idx = ctx->call_count++;

    /* Capture user prompt */
    const char *user_prompt = "";
    if (ctx->kind == PROVIDER_GEMINI) {
        const cJSON *input = cJSON_GetObjectItemCaseSensitive(req, "input");
        if (cJSON_IsString(input) && input->valuestring) {
            user_prompt = input->valuestring;
        }
    } else if (cJSON_IsArray(messages)) {
        const cJSON *m = NULL;
        cJSON_ArrayForEach(m, messages) {
            const cJSON *role = cJSON_GetObjectItemCaseSensitive(m, "role");
            const cJSON *content = cJSON_GetObjectItemCaseSensitive(m, "content");
            if (cJSON_IsString(role) && strcmp(role->valuestring, "user") == 0 &&
                cJSON_IsString(content) && content->valuestring) {
                user_prompt = content->valuestring;
            }
        }
    }
    ctx->prompts[idx] = strdup(user_prompt);
    CHECK(ctx->prompts[idx] != NULL);

    /* Capture structured output schema */
    const cJSON *schema = NULL;
    if (ctx->kind == PROVIDER_OLLAMA) {
        schema = cJSON_GetObjectItemCaseSensitive(req, "format");
    } else if (ctx->kind == PROVIDER_GEMINI) {
        const cJSON *rf = cJSON_GetObjectItemCaseSensitive(req, "response_format");
        if (rf) schema = cJSON_GetObjectItemCaseSensitive(rf, "schema");
    }
    if (schema) {
        ctx->schemas[idx] = cJSON_Duplicate(schema, 1);
    }

    if (keep_alive) {
        ctx->keep_alives[idx] = cJSON_PrintUnformatted(keep_alive);
    }

    cJSON_Delete(req);

    CHECK(ctx->next_reply < ctx->reply_count);
    const char *reply = ctx->replies[ctx->next_reply++];
    *out_http_status = 200;
    *out_body = wrap_provider_response(ctx->kind, reply);
    return 0;
}

static int schema_matches(const cJSON *actual, const char *expected_json) {
    if (!actual || !expected_json) return 0;
    cJSON *expected = cJSON_Parse(expected_json);
    CHECK(expected != NULL);
    int equal = cJSON_Compare(actual, expected, 1);
    cJSON_Delete(expected);
    return equal;
}

typedef struct PhaseLog {
    char phases[32][32];
    int count;
} PhaseLog;

static void record_phase(const AgentProgress *progress, void *user_ctx) {
    PhaseLog *log = (PhaseLog *)user_ctx;
    if (!log || !progress || log->count >= 32) return;
    snprintf(log->phases[log->count], sizeof(log->phases[0]), "%s", progress->phase);
    log->count++;
}

static int phase_log_has(const PhaseLog *log, const char *phase) {
    for (int i = 0; i < log->count; i++) {
        if (strcmp(log->phases[i], phase) == 0) return 1;
    }
    return 0;
}

static const char *const GOOD_SPEC_JSON =
    "{"
    "\"project_name\":\"demo_app\","
    "\"objectives\":[\"1. Build greet module\",\"2. Run end-to-end check\"],"
    "\"tech_stack\":[\"C11\"],"
    "\"rules\":[\"Keep it minimal\"],"
    "\"is_graphical\":false"
    "}";

static const char *const GOOD_ARCH_JSON =
    "{"
    "\"files\":["
    "{\"path\":\"src/a.h\",\"responsibility\":\"declare greet\"},"
    "{\"path\":\"src/a.c\",\"responsibility\":\"implement greet\"}"
    "],"
    "\"style_contract\":\"Use C11 headers and small functions.\\nEntry: src/a.c\""
    "}";

static const char *const GOOD_TASKS_JSON =
    "{"
    "\"goals\":["
    "{\"name\":\"Core\",\"tasks\":["
    "{\"description\":\"Create header a.h\",\"kind\":\"file\",\"file\":\"src/a.h\","
    "\"reads\":[],\"verify\":\"test -f src/a.h\",\"run\":\"\",\"ui\":[]},"
    "{\"description\":\"Create source a.c\",\"kind\":\"file\",\"file\":\"src/a.c\","
    "\"reads\":[\"src/a.h\"],\"verify\":\"test -f src/a.c\",\"run\":\"\",\"ui\":[]}"
    "]},"
    "{\"name\":\"Verify\",\"tasks\":["
    "{\"description\":\"Run final check\",\"kind\":\"run\",\"file\":\"\","
    "\"reads\":[],\"verify\":\"\",\"run\":\"echo ok\",\"ui\":[]}"
    "]}"
    "]"
    "}";

static void test_planner_full_pipeline_happy_path(void) {
    char res_tmpl[] = "/tmp/agemir-gen-res-XXXXXX";
    char proj_tmpl[] = "/tmp/agemir-gen-proj-XXXXXX";
    char saved_env[512];
    int had_env = 0;
    char *res_dir = setup_resource_fixture(res_tmpl, saved_env, sizeof(saved_env), &had_env);
    char *proj_dir = make_temp_dir(proj_tmpl);

    MockPlannerCtx mock;
    memset(&mock, 0, sizeof(mock));
    mock.kind = PROVIDER_OLLAMA;
    mock.replies[0] = GOOD_SPEC_JSON;
    mock.replies[1] = GOOD_ARCH_JSON;
    mock.replies[2] = GOOD_TASKS_JSON;
    mock.reply_count = 3;

    PhaseLog log;
    memset(&log, 0, sizeof(log));
    agent_progress_listener = record_phase;
    agent_progress_context = &log;
    provider_set_transport_hook(mock_planner_transport, &mock);

    ProviderConfig cfg;
    provider_config_init(&cfg, PROVIDER_OLLAMA);
    snprintf(cfg.model, sizeof(cfg.model), "%s", "test-planner");

    int ok = generate_project_with_provider(&cfg, "demo_app", proj_dir,
                                            "Build a tiny greeting library.", 0);

    provider_set_transport_hook(NULL, NULL);
    agent_progress_listener = NULL;
    agent_progress_context = NULL;

    CHECK(ok == 1);
    CHECK(mock.call_count == 3);
    CHECK(mock.unload_count == 1);
    CHECK(schema_matches(mock.schemas[0], AGEMIR_SPEC_SCHEMA));
    CHECK(schema_matches(mock.schemas[1], AGEMIR_ARCHITECTURE_SCHEMA));
    CHECK(schema_matches(mock.schemas[2], AGEMIR_TASKS_SCHEMA));

    /* Stage 3 prompt includes env_probe_format_prompt() output */
    EnvProbeInfo env;
    env_probe_collect(&env);
    char env_block[1024];
    CHECK(env_probe_format_prompt(&env, env_block, sizeof(env_block)) > 0);
    CHECK(strstr(mock.prompts[2], env_block) != NULL);

    /* Generated template and tasks ledger exist */
    char tpl_path[640], tasks_path[640];
    snprintf(tpl_path, sizeof(tpl_path), "%s/demo_app_gen_template.txt", proj_dir);
    snprintf(tasks_path, sizeof(tasks_path), "%s/tasks.txt", proj_dir);
    CHECK(file_exists(tpl_path));
    CHECK(file_exists(tasks_path));

    /* Config registers the generated project */
    char reg_name[64] = "", reg_path[512] = "";
    CHECK(config_project_at(1, reg_name, sizeof(reg_name), reg_path, sizeof(reg_path)) == 1);
    CHECK(strcmp(reg_name, "demo_app") == 0);

    /* Granular phases emitted */
    CHECK(phase_log_has(&log, "preparing"));
    CHECK(phase_log_has(&log, "planning_spec"));
    CHECK(phase_log_has(&log, "planning_architecture"));
    CHECK(phase_log_has(&log, "planning_tasks"));
    CHECK(phase_log_has(&log, "validating"));
    CHECK(phase_log_has(&log, "completed"));

    mock_ctx_free(&mock);
    CHECK(remove_tree(proj_dir) == 0);
    if (had_env) {
        CHECK(setenv("AGEMIR_RESOURCE_DIR", saved_env, 1) == 0);
    } else {
        CHECK(unsetenv("AGEMIR_RESOURCE_DIR") == 0);
    }
    CHECK(remove_tree(res_dir) == 0);
}

static void test_planner_repairs_stage1_and_stage2_with_own_schemas(void) {
    char res_tmpl[] = "/tmp/agemir-gen-s12-res-XXXXXX";
    char proj_tmpl[] = "/tmp/agemir-gen-s12-proj-XXXXXX";
    char saved_env[512];
    int had_env = 0;
    char *res_dir = setup_resource_fixture(res_tmpl, saved_env, sizeof(saved_env), &had_env);
    char *proj_dir = make_temp_dir(proj_tmpl);

    const char *bad_spec =
        "{"
        "\"project_name\":\"demo_app\","
        "\"objectives\":[],"
        "\"tech_stack\":[\"C11\"],"
        "\"rules\":[],"
        "\"is_graphical\":false"
        "}";
    const char *bad_arch =
        "{"
        "\"files\":[{\"path\":\"../evil.c\",\"responsibility\":\"bad escape\"}],"
        "\"style_contract\":\"Use C11.\""
        "}";

    MockPlannerCtx mock;
    memset(&mock, 0, sizeof(mock));
    mock.kind = PROVIDER_OLLAMA;
    mock.replies[0] = bad_spec;
    mock.replies[1] = GOOD_SPEC_JSON;
    mock.replies[2] = bad_arch;
    mock.replies[3] = GOOD_ARCH_JSON;
    mock.replies[4] = GOOD_TASKS_JSON;
    mock.reply_count = 5;

    PhaseLog log;
    memset(&log, 0, sizeof(log));
    agent_progress_listener = record_phase;
    agent_progress_context = &log;
    provider_set_transport_hook(mock_planner_transport, &mock);

    ProviderConfig cfg;
    provider_config_init(&cfg, PROVIDER_OLLAMA);
    snprintf(cfg.model, sizeof(cfg.model), "%s", "test-planner");

    int ok = generate_project_with_provider(&cfg, "demo_app", proj_dir,
                                            "Build a tiny greeting library.", 0);

    provider_set_transport_hook(NULL, NULL);
    agent_progress_listener = NULL;
    agent_progress_context = NULL;

    CHECK(ok == 1);
    CHECK(mock.call_count == 5);
    CHECK(mock.unload_count == 1);

    /* Stage 1 repair uses AGEMIR_SPEC_SCHEMA (not AGEMIR_TASKS_SCHEMA) */
    CHECK(schema_matches(mock.schemas[0], AGEMIR_SPEC_SCHEMA));
    CHECK(schema_matches(mock.schemas[1], AGEMIR_SPEC_SCHEMA));
    CHECK(!schema_matches(mock.schemas[1], AGEMIR_TASKS_SCHEMA));
    CHECK(strstr(mock.prompts[1], bad_spec) != NULL);
    CHECK(strstr(mock.prompts[1], "objectives") != NULL);

    /* Stage 2 repair uses AGEMIR_ARCHITECTURE_SCHEMA */
    CHECK(schema_matches(mock.schemas[2], AGEMIR_ARCHITECTURE_SCHEMA));
    CHECK(schema_matches(mock.schemas[3], AGEMIR_ARCHITECTURE_SCHEMA));
    CHECK(strstr(mock.prompts[3], bad_arch) != NULL);
    CHECK(strstr(mock.prompts[3], "../evil.c") != NULL);

    /* Stage 3 uses AGEMIR_TASKS_SCHEMA */
    CHECK(schema_matches(mock.schemas[4], AGEMIR_TASKS_SCHEMA));
    CHECK(phase_log_has(&log, "repairing"));

    mock_ctx_free(&mock);
    CHECK(remove_tree(proj_dir) == 0);
    if (had_env) {
        CHECK(setenv("AGEMIR_RESOURCE_DIR", saved_env, 1) == 0);
    } else {
        CHECK(unsetenv("AGEMIR_RESOURCE_DIR") == 0);
    }
    CHECK(remove_tree(res_dir) == 0);
}

static void test_planner_repairs_stage3_multiple_errors(void) {
    char res_tmpl[] = "/tmp/agemir-gen-s3-res-XXXXXX";
    char proj_tmpl[] = "/tmp/agemir-gen-s3-proj-XXXXXX";
    char saved_env[512];
    int had_env = 0;
    char *res_dir = setup_resource_fixture(res_tmpl, saved_env, sizeof(saved_env), &had_env);
    char *proj_dir = make_temp_dir(proj_tmpl);

    const char *bad_tasks =
        "{"
        "\"goals\":["
        "{\"name\":\"Core\",\"tasks\":["
        "{\"description\":\"Create header first\",\"kind\":\"file\",\"file\":\"src/a.h\","
        "\"reads\":[\"src/a.c\"],\"verify\":\"test -f src/a.h\",\"run\":\"\",\"ui\":[]},"
        "{\"description\":\"Create source second\",\"kind\":\"file\",\"file\":\"src/a.c\","
        "\"reads\":[],\"verify\":\"test -f src/a.c\",\"run\":\"\",\"ui\":[]}"
        "]}"
        "]"
        "}";

    MockPlannerCtx mock;
    memset(&mock, 0, sizeof(mock));
    mock.kind = PROVIDER_OLLAMA;
    mock.replies[0] = GOOD_SPEC_JSON;
    mock.replies[1] = GOOD_ARCH_JSON;
    mock.replies[2] = bad_tasks;
    mock.replies[3] = GOOD_TASKS_JSON;
    mock.reply_count = 4;

    provider_set_transport_hook(mock_planner_transport, &mock);

    ProviderConfig cfg;
    provider_config_init(&cfg, PROVIDER_OLLAMA);
    snprintf(cfg.model, sizeof(cfg.model), "%s", "test-planner");

    int ok = generate_project_with_provider(&cfg, "demo_app", proj_dir,
                                            "Build a tiny greeting library.", 0);

    provider_set_transport_hook(NULL, NULL);

    CHECK(ok == 1);
    CHECK(mock.call_count == 4);
    CHECK(mock.unload_count == 1);
    CHECK(schema_matches(mock.schemas[2], AGEMIR_TASKS_SCHEMA));
    CHECK(schema_matches(mock.schemas[3], AGEMIR_TASKS_SCHEMA));
    CHECK(strstr(mock.prompts[3], "READS") != NULL);
    CHECK(strstr(mock.prompts[3], "RUN") != NULL);
    CHECK(strstr(mock.prompts[3], bad_tasks) != NULL);

    mock_ctx_free(&mock);
    CHECK(remove_tree(proj_dir) == 0);
    if (had_env) {
        CHECK(setenv("AGEMIR_RESOURCE_DIR", saved_env, 1) == 0);
    } else {
        CHECK(unsetenv("AGEMIR_RESOURCE_DIR") == 0);
    }
    CHECK(remove_tree(res_dir) == 0);
}

static void test_planner_cross_provider_output_parity(void) {
    char res_tmpl[] = "/tmp/agemir-gen-par-res-XXXXXX";
    char proj_a_tmpl[] = "/tmp/agemir-gen-par-a-XXXXXX";
    char proj_b_tmpl[] = "/tmp/agemir-gen-par-b-XXXXXX";
    char saved_env[512];
    int had_env = 0;
    char *res_dir = setup_resource_fixture(res_tmpl, saved_env, sizeof(saved_env), &had_env);
    char *proj_a = make_temp_dir(proj_a_tmpl);
    char *proj_b = make_temp_dir(proj_b_tmpl);

    /* Run via Ollama */
    MockPlannerCtx mock_ollama;
    memset(&mock_ollama, 0, sizeof(mock_ollama));
    mock_ollama.kind = PROVIDER_OLLAMA;
    mock_ollama.replies[0] = GOOD_SPEC_JSON;
    mock_ollama.replies[1] = GOOD_ARCH_JSON;
    mock_ollama.replies[2] = GOOD_TASKS_JSON;
    mock_ollama.reply_count = 3;

    ProviderConfig ollama_cfg;
    provider_config_init(&ollama_cfg, PROVIDER_OLLAMA);
    snprintf(ollama_cfg.model, sizeof(ollama_cfg.model), "%s", "test-planner");

    provider_set_transport_hook(mock_planner_transport, &mock_ollama);
    CHECK(generate_project_with_provider(&ollama_cfg, "demo_app", proj_a,
                                         "Build a tiny greeting library.", 0) == 1);
    provider_set_transport_hook(NULL, NULL);
    CHECK(mock_ollama.unload_count == 1);

    /* Run via Gemini */
    MockPlannerCtx mock_gemini;
    memset(&mock_gemini, 0, sizeof(mock_gemini));
    mock_gemini.kind = PROVIDER_GEMINI;
    mock_gemini.replies[0] = GOOD_SPEC_JSON;
    mock_gemini.replies[1] = GOOD_ARCH_JSON;
    mock_gemini.replies[2] = GOOD_TASKS_JSON;
    mock_gemini.reply_count = 3;

    ProviderConfig gemini_cfg;
    provider_config_init(&gemini_cfg, PROVIDER_GEMINI);
    snprintf(gemini_cfg.api_key, sizeof(gemini_cfg.api_key), "%s", "test-secret-gemini-key");

    provider_set_transport_hook(mock_planner_transport, &mock_gemini);
    CHECK(generate_project_with_provider(&gemini_cfg, "demo_app", proj_b,
                                         "Build a tiny greeting library.", 0) == 1);
    provider_set_transport_hook(NULL, NULL);
    CHECK(mock_gemini.unload_count == 0);

    char tpl_a_path[640], tpl_b_path[640];
    snprintf(tpl_a_path, sizeof(tpl_a_path), "%s/demo_app_gen_template.txt", proj_a);
    snprintf(tpl_b_path, sizeof(tpl_b_path), "%s/demo_app_gen_template.txt", proj_b);
    char *tpl_a = read_file_all(tpl_a_path);
    char *tpl_b = read_file_all(tpl_b_path);
    CHECK(strcmp(tpl_a, tpl_b) == 0);

    free(tpl_a);
    free(tpl_b);
    mock_ctx_free(&mock_ollama);
    mock_ctx_free(&mock_gemini);
    CHECK(remove_tree(proj_a) == 0);
    CHECK(remove_tree(proj_b) == 0);
    if (had_env) {
        CHECK(setenv("AGEMIR_RESOURCE_DIR", saved_env, 1) == 0);
    } else {
        CHECK(unsetenv("AGEMIR_RESOURCE_DIR") == 0);
    }
    CHECK(remove_tree(res_dir) == 0);
}

int main(void) {
    test_schemas_are_valid_json_with_strict_fields();
    test_validate_collects_all_errors();
    test_parse_stage_jsons_and_style_limit();
    test_compile_template_round_trips_parse_template();
    test_parse_template_round_trips_max_style_line();
    test_planner_full_pipeline_happy_path();
    test_planner_repairs_stage1_and_stage2_with_own_schemas();
    test_planner_repairs_stage3_multiple_errors();
    test_planner_cross_provider_output_parity();
    printf("test-layered-planner: OK\n");
    return 0;
}
