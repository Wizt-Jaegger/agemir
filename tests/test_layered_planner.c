#define _POSIX_C_SOURCE 200809L

#include "../projectLibraries/planner_schemas.h"
#include "../projectLibraries/project.h"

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

int main(void) {
    test_schemas_are_valid_json_with_strict_fields();
    test_validate_collects_all_errors();
    test_parse_stage_jsons_and_style_limit();
    test_compile_template_round_trips_parse_template();
    printf("test-layered-planner: OK\n");
    return 0;
}
