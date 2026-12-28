#ifndef GENERATOR_H
#define GENERATOR_H

#include "agent.h"
#include "env_probe.h"
#include "provider.h"
#include "planner_schemas.h"

#define MAX_DESCRIPTION_BYTES 4000
#define GENERATOR_PAYLOAD_NAME ".agemir_gen_payload.txt"
#define GENERATOR_STDERR_NAME ".agemir_gen_stderr.txt"
#define GENERATOR_STAGE1_MAX_REPAIRS 2
#define GENERATOR_STAGE2_MAX_REPAIRS 2
#define GENERATOR_STAGE3_MAX_REPAIRS 3
#define GENERATOR_PLANNER_KEEP_ALIVE_SEC 300
#define GENERATOR_ERROR_BUF_SIZE 4096

// Reads lines until the user sends an empty one.
void read_description(char* buffer, size_t size) {
    buffer[0] = '\0';
    char line[512];

    while (1) {
        read_line(line, sizeof(line));
        if (line[0] == '\0') break;
        if (strlen(buffer) + strlen(line) + 2 < size) {
            strcat(buffer, line);
            strcat(buffer, "\n");
        }
    }
}

// File names found in the UI templates folder (info.txt excluded), separated by commas.
void list_ui_templates(char* out, size_t size) {
    out[0] = '\0';

    char command[1024];
    snprintf(command, sizeof(command), LIST_DIR_FORMAT, UI_TEMPLATES_DIR);
    FILE *pipe = POPEN(command, "r");
    if (!pipe) return;

    char line[256];
    while (fgets(line, sizeof(line), pipe)) {
        line[strcspn(line, "\r\n")] = '\0';
        if (line[0] == '\0' || strcmp(line, "info.txt") == 0) continue;
        if (strlen(out) + strlen(line) + 3 >= size) break;

        if (out[0] != '\0') strcat(out, ",");
        strcat(out, line);
    }
    PCLOSE(pipe);
}

// The user chose the project name, so the template always uses exactly that name.
char* force_project_name(const char* text, const char* name) {
    size_t capacity = strlen(text) + strlen(name) + 32;
    char* result = malloc(capacity);
    if (!result) return NULL;

    size_t written = (size_t)snprintf(result, capacity, "PROJECT_NAME: %s\n", name);
    const char* line = text;

    while (*line) {
        const char* end = strchr(line, '\n');
        size_t length = end ? (size_t)(end - line) + 1 : strlen(line);

        const char* probe = line;
        while (probe < line + length && (*probe == ' ' || *probe == '\t')) probe++;
        if (strncmp(probe, "PROJECT_NAME", 12) != 0) {
            memcpy(result + written, line, length);
            written += length;
        }
        line += length;
    }
    result[written] = '\0';
    return result;
}

int write_generator_payload(const char* payload_path, const char* name, const char* description,
                            int graphical, const char* feedback) {
    FILE *payload = fopen(payload_path, "w");
    if (!payload) return 0;

    char* guide = read_file_capped(TEMPLATE_SOURCE, MAX_INCLUDED_BYTES);
    char* example = read_file_capped(EXAMPLE_TEMPLATE_PATH, MAX_INCLUDED_BYTES);

    fprintf(payload,
            "SYSTEM: You write project templates for Agemir, a tool where a small local AI model builds a project "
            "one small task at a time.\n"
            "Reply with ONLY the complete template inside a single fenced code block. Follow the FORMAT GUIDE exactly.\n"
            "Rules:\n"
            "- PROJECT_NAME must be %s.\n"
            "- Elephant memory: list every requested outcome as a numbered OBJECTIVE (1023 bytes total). Use RULES for constraints "
            "and STYLE for a compact shared contract (paths, exact signatures, data shapes and entry point).\n"
            "- Goldfish tasks: give each task one behavior and one small file, or one RUN command. "
            "Split large features into modules a small coding model can generate in one reply. "
            "Name the requirement and the expected result in the TASK description (max 300 characters).\n"
            "- Order work from shared interfaces to features to integration. READS may name only earlier FILE "
            "outputs and should list just the direct dependencies.\n"
            "- Use VERIFY for executable acceptance checks, including expected behavior when possible. "
            "Add a final RUN task that runs the end-to-end checks against the requested outcomes. "
            "Use commands supported by the requested stack and operating system.\n\n",
            name);
    fprintf(payload, "### FORMAT GUIDE ###\n%s\n\n### EXAMPLE OF A GOOD TEMPLATE ###\n%s\n\n",
            guide ? guide : "", example ? example : "");

    if (graphical) {
        char templates[512];
        list_ui_templates(templates, sizeof(templates));
        fprintf(payload,
                "### THIS IS A GRAPHICAL PROJECT ###\n"
                "Available UI templates: %s\n"
                "For tasks that build user interface pieces add a UI line with names taken ONLY from that list, "
                "for example UI: navbar.md,login-menu.md. If the list is empty, do not use UI.\n\n",
                templates[0] != '\0' ? templates : "(none)");
    }

    fprintf(payload, "### PROJECT DESCRIPTION ###\n%s\n", description);
    if (feedback[0] != '\0') {
        fprintf(payload, "\n### YOUR PREVIOUS TEMPLATE WAS REJECTED ###\n%s\n", feedback);
    }
    fprintf(payload, "\nREMINDER: reply with ONLY the template in one fenced code block.\n");

    free(guide);
    free(example);
    fclose(payload);
    return 1;
}

// These checks apply to generated templates. Imported templates keep their existing format.
int validate_generated_plan(const Project* project, char* error, size_t error_size) {
    return validate_generated_plan_collect_errors(project, error, error_size);
}

static int gen_append_str(ProviderDynBuf* buf, const char* text) {
    if (!buf || !text) return 1;
    size_t len = strlen(text);
    if (len == 0) return 1;
    return provider_dynbuf_append(buf, text, len);
}

static int gen_append_error_block(ProviderDynBuf* buf, const char* prev_json,
                                  const char* errors) {
    if (!gen_append_str(buf, "\n### PREVIOUS INVALID JSON ###\n") ||
        !gen_append_str(buf, prev_json ? prev_json : "") ||
        !gen_append_str(buf, "\n\n### VALIDATION ERRORS ###\n") ||
        !gen_append_str(buf, errors ? errors : "") ||
        !gen_append_str(buf, "\n\nFix every error listed above and return valid JSON matching the schema.\n")) {
        return 0;
    }
    return 1;
}

static void gen_set_redacted_reason(char* out, size_t out_size, const char* msg,
                                    const char* secret) {
    provider_copy_redacted_snippet(msg ? msg : "Project generation failed.",
                                   out, out_size, secret);
}

// Multi-stage schema-driven generator.
// Saves the compiled template as <name>_gen_template.txt inside the project folder.
int generate_project_with_provider(const ProviderConfig* provider_cfg,
                                   const char* name,
                                   const char* project_path,
                                   const char* description,
                                   int graphical) {
    if (!provider_cfg || !name || !is_valid_name(name) ||
        !project_path || !project_path[0] ||
        !description || !description[0]) {
        agent_report("failed", 0, 0, NULL, 0, 0, 0, 1,
                     "Valid provider config, project name, path, and description are required.");
        return 0;
    }

    agent_report("preparing", 0, 0, NULL, 0, 0, 0, 0, "Preparing project generation.");

#if !OLLAMA_ENABLED
    if (!provider_has_transport_hook()) {
        if (provider_cfg->kind != PROVIDER_OLLAMA) {
            const char* msg = "Online providers are disabled in simulation builds.";
            printf("%s %s\n", ui_strings[55], msg);
            agent_report("failed", 0, 0, NULL, 0, 0, 0, 1, msg);
            return 0;
        }

        char sim_resolved[1024];
        MKDIR(project_path);
        resolve_path(project_path, sim_resolved, sizeof(sim_resolved));

        char sim_template_path[2200], sim_file_name[128];
        snprintf(sim_file_name, sizeof(sim_file_name), "%s_gen_template.txt", name);
        join_path(sim_template_path, sizeof(sim_template_path), sim_resolved, sim_file_name);

        char* example = read_file(EXAMPLE_TEMPLATE_PATH);
        if (!example) {
            const char* msg = "Could not read example template for simulation.";
            printf("%s %s\n", ui_strings[55], msg);
            agent_report("failed", 0, 0, NULL, 0, 0, 0, 1, msg);
            return 0;
        }
        char* forced = force_project_name(example, name);
        free(example);
        if (!forced || !write_text_file(sim_template_path, forced)) {
            free(forced);
            const char* msg = "Could not write simulated template.";
            printf("%s %s\n", ui_strings[55], msg);
            agent_report("failed", 0, 0, NULL, 0, 0, 0, 1, msg);
            return 0;
        }
        free(forced);

        Project* sim_project = calloc(1, sizeof(Project));
        char sim_err[GENERATOR_ERROR_BUF_SIZE] = "";
        int sim_ok = sim_project &&
                     parse_template(sim_template_path, sim_project, sim_err, sizeof(sim_err)) &&
                     import_project(sim_template_path, sim_resolved);
        int sim_tasks = sim_project ? sim_project->task_count : 0;
        if (sim_project) {
            free(sim_project->style);
            free(sim_project);
        }
        if (!sim_ok) {
            char reason[200];
            gen_set_redacted_reason(reason, sizeof(reason),
                                    sim_err[0] ? sim_err : "Simulated template import failed.",
                                    provider_cfg->api_key);
            agent_report("failed", 0, 0, NULL, 0, 0, 0, 1, reason);
            return 0;
        }
        printf("%s %s\n", ui_strings[23], sim_template_path);
        agent_report("completed", sim_tasks, 0, NULL, 0, 0, 1, 0, "");
        return 1;
    }
#endif

    if (provider_cfg->kind == PROVIDER_OLLAMA && !provider_has_transport_hook()) {
        if (!ensure_ollama_ready() || !ensure_model(provider_cfg->model)) {
            agent_report("failed", 0, 0, NULL, 0, 0, 0, 1,
                         "Ollama or the selected model is not ready.");
            return 0;
        }
    }

    ProviderConfig call_cfg = *provider_cfg;
    if (call_cfg.kind == PROVIDER_OLLAMA) {
        call_cfg.keep_alive_seconds = GENERATOR_PLANNER_KEEP_ALIVE_SEC;
    }

    char resolved[1024];
    MKDIR(project_path);
    resolve_path(project_path, resolved, sizeof(resolved));

    char template_path[2200], file_name[128];
    snprintf(file_name, sizeof(file_name), "%s_gen_template.txt", name);
    join_path(template_path, sizeof(template_path), resolved, file_name);

    EnvProbeInfo env;
    env_probe_collect(&env);
    char env_block[1024];
    if (env_probe_format_prompt(&env, env_block, sizeof(env_block)) < 0) {
        snprintf(env_block, sizeof(env_block),
                 "OS: %s\nAvailable tools: (unknown)\nMissing tools: (unknown)\n", OS_NAME);
    }

    int result = 0;
    int should_unload = 0;
    int total_tasks = 0;
    char fail_reason[200] = "";
    char stage_err[GENERATOR_ERROR_BUF_SIZE] = "";
    char* last_json = NULL;
    char* style = NULL;
    char* compiled = NULL;
    Project* project = NULL;
    ProjectSpec spec;
    PlannedFile planned_files[MAX_PLANNED_FILES];
    int planned_count = 0;
    memset(&spec, 0, sizeof(spec));
    memset(planned_files, 0, sizeof(planned_files));

    /* Stage 1: Specification */
    int stage1_ok = 0;
    int stage1_attempts = 1 + GENERATOR_STAGE1_MAX_REPAIRS;
    const char* stage1_system =
        "You are Stage 1 (specification planner) for Agemir. "
        "Return ONLY valid JSON matching the provided schema.\n"
        "Rules:\n"
        "- project_name must be the exact requested name.\n"
        "- List every requested outcome as a numbered objective (within 1023 bytes total).\n"
        "- List concise tech_stack entries (within 511 bytes total) and rules (within 1023 bytes total).\n"
        "- Set is_graphical to true if the project includes a user interface.";

    for (int attempt = 1; attempt <= stage1_attempts; attempt++) {
        ProviderDynBuf prompt = {NULL, 0, 0};
        if (!gen_append_str(&prompt, "PROJECT_NAME: ") ||
            !gen_append_str(&prompt, name) ||
            !gen_append_str(&prompt, "\nGRAPHICAL_HINT: ") ||
            !gen_append_str(&prompt, graphical ? "true" : "false") ||
            !gen_append_str(&prompt, "\n\n### PROJECT DESCRIPTION ###\n") ||
            !gen_append_str(&prompt, description) ||
            !gen_append_str(&prompt, "\n")) {
            free(prompt.data);
            gen_set_redacted_reason(fail_reason, sizeof(fail_reason),
                                    "Out of memory building Stage 1 prompt.",
                                    call_cfg.api_key);
            goto cleanup;
        }
        if (attempt > 1 && !gen_append_error_block(&prompt, last_json, stage_err)) {
            free(prompt.data);
            gen_set_redacted_reason(fail_reason, sizeof(fail_reason),
                                    "Out of memory building Stage 1 repair prompt.",
                                    call_cfg.api_key);
            goto cleanup;
        }

        agent_report(attempt == 1 ? "planning_spec" : "repairing",
                     0, 0, NULL, attempt, 0, 0, 0,
                     attempt == 1 ? "Planning project specification."
                                  : "Repairing project specification.");

        ProviderRequest req = {
            stage1_system,
            prompt.data,
            AGEMIR_SPEC_SCHEMA,
            "planning_spec",
            "planning_spec",
            0
        };
        ProviderResponse resp;
        should_unload = 1;
        int ok = provider_complete(&call_cfg, &req, &resp);
        free(prompt.data);

        if (!ok) {
            char redacted[512];
            provider_copy_redacted_snippet(resp.error, redacted, sizeof(redacted),
                                           call_cfg.api_key);
            printf("%s %s\n", ui_strings[55], redacted);
            gen_set_redacted_reason(fail_reason, sizeof(fail_reason),
                                    redacted, call_cfg.api_key);
            provider_response_free(&resp);
            goto cleanup;
        }

        free(last_json);
        last_json = resp.text;
        resp.text = NULL;
        provider_response_free(&resp);

        stage_err[0] = '\0';
        if (parse_spec_json(last_json, name, &spec, stage_err, sizeof(stage_err))) {
            stage1_ok = 1;
            break;
        }
        printf("%s %s\n", ui_strings[27], stage_err);
    }

    free(last_json);
    last_json = NULL;
    if (!stage1_ok) {
        gen_set_redacted_reason(fail_reason, sizeof(fail_reason),
                                stage_err[0] ? stage_err : "Stage 1 specification validation failed.",
                                call_cfg.api_key);
        goto cleanup;
    }

    /* Stage 2: Architecture */
    int is_graphical = graphical || spec.is_graphical;
    char ui_templates[512] = "";
    if (is_graphical) {
        list_ui_templates(ui_templates, sizeof(ui_templates));
    }

    int stage2_ok = 0;
    int stage2_attempts = 1 + GENERATOR_STAGE2_MAX_REPAIRS;
    const char* stage2_system =
        "You are Stage 2 (architecture planner) for Agemir. "
        "Return ONLY valid JSON matching the provided schema.\n"
        "Rules:\n"
        "- files must contain safe relative project paths only (no leading /, no .., no drive letters).\n"
        "- Give each file one small, clear responsibility.\n"
        "- Write a compact shared style_contract (max 8192 bytes) listing paths, exact signatures, "
        "data shapes, and entry point.";

    for (int attempt = 1; attempt <= stage2_attempts; attempt++) {
        ProviderDynBuf prompt = {NULL, 0, 0};
        if (!gen_append_str(&prompt, "PROJECT_NAME: ") ||
            !gen_append_str(&prompt, spec.project_name) ||
            !gen_append_str(&prompt, "\n\n### OBJECTIVES ###\n") ||
            !gen_append_str(&prompt, spec.objective) ||
            !gen_append_str(&prompt, "\n\n### TECH STACK ###\n") ||
            !gen_append_str(&prompt, spec.tech_stack) ||
            !gen_append_str(&prompt, "\n\n### RULES ###\n") ||
            !gen_append_str(&prompt, spec.rules) ||
            !gen_append_str(&prompt, "\n")) {
            free(prompt.data);
            gen_set_redacted_reason(fail_reason, sizeof(fail_reason),
                                    "Out of memory building Stage 2 prompt.",
                                    call_cfg.api_key);
            goto cleanup;
        }
        if (is_graphical) {
            if (!gen_append_str(&prompt, "\n### AVAILABLE UI TEMPLATES ###\n") ||
                !gen_append_str(&prompt, ui_templates[0] ? ui_templates : "(none)") ||
                !gen_append_str(&prompt, "\n")) {
                free(prompt.data);
                gen_set_redacted_reason(fail_reason, sizeof(fail_reason),
                                        "Out of memory building Stage 2 UI section.",
                                        call_cfg.api_key);
                goto cleanup;
            }
        }
        if (attempt > 1 && !gen_append_error_block(&prompt, last_json, stage_err)) {
            free(prompt.data);
            gen_set_redacted_reason(fail_reason, sizeof(fail_reason),
                                    "Out of memory building Stage 2 repair prompt.",
                                    call_cfg.api_key);
            goto cleanup;
        }

        agent_report(attempt == 1 ? "planning_architecture" : "repairing",
                     0, 0, NULL, attempt, 0, 0, 0,
                     attempt == 1 ? "Planning project architecture."
                                  : "Repairing project architecture.");

        ProviderRequest req = {
            stage2_system,
            prompt.data,
            AGEMIR_ARCHITECTURE_SCHEMA,
            "planning_architecture",
            "planning_architecture",
            0
        };
        ProviderResponse resp;
        int ok = provider_complete(&call_cfg, &req, &resp);
        free(prompt.data);

        if (!ok) {
            char redacted[512];
            provider_copy_redacted_snippet(resp.error, redacted, sizeof(redacted),
                                           call_cfg.api_key);
            printf("%s %s\n", ui_strings[55], redacted);
            gen_set_redacted_reason(fail_reason, sizeof(fail_reason),
                                    redacted, call_cfg.api_key);
            provider_response_free(&resp);
            goto cleanup;
        }

        free(last_json);
        last_json = resp.text;
        resp.text = NULL;
        provider_response_free(&resp);

        free(style);
        style = NULL;
        planned_count = 0;
        stage_err[0] = '\0';
        if (parse_architecture_json(last_json, planned_files, MAX_PLANNED_FILES,
                                    &planned_count, &style,
                                    stage_err, sizeof(stage_err))) {
            stage2_ok = 1;
            break;
        }
        printf("%s %s\n", ui_strings[27], stage_err);
    }

    free(last_json);
    last_json = NULL;
    if (!stage2_ok) {
        gen_set_redacted_reason(fail_reason, sizeof(fail_reason),
                                stage_err[0] ? stage_err : "Stage 2 architecture validation failed.",
                                call_cfg.api_key);
        goto cleanup;
    }

    /* Stage 3 & Stage 4: Tasks planning + validation/repair loop */
    int stage3_ok = 0;
    int stage3_attempts = 1 + GENERATOR_STAGE3_MAX_REPAIRS;
    const char* stage3_system =
        "You are Stage 3 (task planner) for Agemir. "
        "Return ONLY valid JSON matching the provided schema.\n"
        "Rules:\n"
        "- Give each task one behavior and one small file (kind \"file\"), or one RUN command (kind \"run\").\n"
        "- Keep each description within 1 to 300 bytes.\n"
        "- For kind \"file\", leave run empty. For kind \"run\", leave file and verify empty.\n"
        "- Order work from shared interfaces to features to integration. reads may list ONLY earlier file outputs.\n"
        "- End with a final kind \"run\" task checking the integrated project.\n"
        "- Use only commands and tools supported by the reported OS and available tools.\n"
        "- For ui entries, use ONLY names from Available UI templates (or empty array if none).";

    for (int attempt = 1; attempt <= stage3_attempts; attempt++) {
        ProviderDynBuf prompt = {NULL, 0, 0};
        if (!gen_append_str(&prompt, "PROJECT_NAME: ") ||
            !gen_append_str(&prompt, spec.project_name) ||
            !gen_append_str(&prompt, "\n\n### OBJECTIVES ###\n") ||
            !gen_append_str(&prompt, spec.objective) ||
            !gen_append_str(&prompt, "\n\n### TECH STACK ###\n") ||
            !gen_append_str(&prompt, spec.tech_stack) ||
            !gen_append_str(&prompt, "\n\n### RULES ###\n") ||
            !gen_append_str(&prompt, spec.rules) ||
            !gen_append_str(&prompt, "\n\n### ENVIRONMENT ###\n") ||
            !gen_append_str(&prompt, env_block) ||
            !gen_append_str(&prompt, "\n### PLANNED FILES ###\n")) {
            free(prompt.data);
            gen_set_redacted_reason(fail_reason, sizeof(fail_reason),
                                    "Out of memory building Stage 3 prompt.",
                                    call_cfg.api_key);
            goto cleanup;
        }
        for (int i = 0; i < planned_count; i++) {
            if (!gen_append_str(&prompt, "- ") ||
                !gen_append_str(&prompt, planned_files[i].path) ||
                !gen_append_str(&prompt, ": ") ||
                !gen_append_str(&prompt, planned_files[i].responsibility) ||
                !gen_append_str(&prompt, "\n")) {
                free(prompt.data);
                gen_set_redacted_reason(fail_reason, sizeof(fail_reason),
                                        "Out of memory building Stage 3 file list.",
                                        call_cfg.api_key);
                goto cleanup;
            }
        }
        if (!gen_append_str(&prompt, "\n### STYLE CONTRACT ###\n") ||
            !gen_append_str(&prompt, style ? style : "") ||
            !gen_append_str(&prompt, "\n")) {
            free(prompt.data);
            gen_set_redacted_reason(fail_reason, sizeof(fail_reason),
                                    "Out of memory building Stage 3 style section.",
                                    call_cfg.api_key);
            goto cleanup;
        }
        if (is_graphical) {
            if (!gen_append_str(&prompt, "\n### AVAILABLE UI TEMPLATES ###\n") ||
                !gen_append_str(&prompt, ui_templates[0] ? ui_templates : "(none)") ||
                !gen_append_str(&prompt, "\n")) {
                free(prompt.data);
                gen_set_redacted_reason(fail_reason, sizeof(fail_reason),
                                        "Out of memory building Stage 3 UI section.",
                                        call_cfg.api_key);
                goto cleanup;
            }
        }
        if (attempt > 1 && !gen_append_error_block(&prompt, last_json, stage_err)) {
            free(prompt.data);
            gen_set_redacted_reason(fail_reason, sizeof(fail_reason),
                                    "Out of memory building Stage 3 repair prompt.",
                                    call_cfg.api_key);
            goto cleanup;
        }

        agent_report(attempt == 1 ? "planning_tasks" : "repairing",
                     0, 0, NULL, attempt, 0, 0, 0,
                     attempt == 1 ? "Planning project tasks."
                                  : "Repairing project tasks.");

        ProviderRequest req = {
            stage3_system,
            prompt.data,
            AGEMIR_TASKS_SCHEMA,
            "planning_tasks",
            "planning_tasks",
            0
        };
        ProviderResponse resp;
        int ok = provider_complete(&call_cfg, &req, &resp);
        free(prompt.data);

        if (!ok) {
            char redacted[512];
            provider_copy_redacted_snippet(resp.error, redacted, sizeof(redacted),
                                           call_cfg.api_key);
            printf("%s %s\n", ui_strings[55], redacted);
            gen_set_redacted_reason(fail_reason, sizeof(fail_reason),
                                    redacted, call_cfg.api_key);
            provider_response_free(&resp);
            goto cleanup;
        }

        free(last_json);
        last_json = resp.text;
        resp.text = NULL;
        provider_response_free(&resp);

        if (project) {
            free(project->style);
            free(project);
        }
        project = calloc(1, sizeof(Project));
        if (!project) {
            gen_set_redacted_reason(fail_reason, sizeof(fail_reason),
                                    "Out of memory allocating project.",
                                    call_cfg.api_key);
            goto cleanup;
        }
        snprintf(project->name, sizeof(project->name), "%s", spec.project_name);
        snprintf(project->objective, sizeof(project->objective), "%s", spec.objective);
        snprintf(project->tech_stack, sizeof(project->tech_stack), "%s", spec.tech_stack);
        snprintf(project->rules, sizeof(project->rules), "%s", spec.rules);
        project->style = provider_strdup(style ? style : "");
        if (!project->style) {
            gen_set_redacted_reason(fail_reason, sizeof(fail_reason),
                                    "Out of memory copying style contract.",
                                    call_cfg.api_key);
            goto cleanup;
        }

        char parse_err[GENERATOR_ERROR_BUF_SIZE] = "";
        int parsed_ok = parse_tasks_json(last_json, project, parse_err, sizeof(parse_err));

        agent_report("validating", project->task_count, 0, NULL, attempt, 0, 0, 0,
                     "Validating generated plan.");

        char val_err[GENERATOR_ERROR_BUF_SIZE] = "";
        int valid_ok = 0;
        if (project->task_count > 0) {
            valid_ok = validate_generated_plan_collect_errors(project, val_err, sizeof(val_err));
        } else if (parsed_ok) {
            valid_ok = validate_generated_plan_collect_errors(project, val_err, sizeof(val_err));
        }

        if (parsed_ok && valid_ok) {
            stage3_ok = 1;
            break;
        }

        stage_err[0] = '\0';
        if (!parsed_ok && parse_err[0]) {
            planner_append_error(stage_err, sizeof(stage_err), "%s", parse_err);
        }
        if (!valid_ok && val_err[0]) {
            planner_append_error(stage_err, sizeof(stage_err), "%s", val_err);
        }
        if (stage_err[0] == '\0') {
            planner_append_error(stage_err, sizeof(stage_err),
                                 "Stage 3 tasks validation failed.");
        }
        printf("%s %s\n", ui_strings[27], stage_err);
    }

    free(last_json);
    last_json = NULL;
    if (!stage3_ok) {
        gen_set_redacted_reason(fail_reason, sizeof(fail_reason),
                                stage_err[0] ? stage_err : "Stage 3 tasks validation failed.",
                                call_cfg.api_key);
        goto cleanup;
    }

    compiled = compile_project_to_template(project);
    if (!compiled || !write_text_file(template_path, compiled)) {
        gen_set_redacted_reason(fail_reason, sizeof(fail_reason),
                                "Failed to compile or save generated template.",
                                call_cfg.api_key);
        goto cleanup;
    }

    /* Sanity check: round-trip the saved template through parse_template() + validator. */
    {
        Project* verify_proj = calloc(1, sizeof(Project));
        char verify_err[GENERATOR_ERROR_BUF_SIZE] = "";
        int verified = verify_proj &&
                       parse_template(template_path, verify_proj, verify_err, sizeof(verify_err)) &&
                       validate_generated_plan(verify_proj, verify_err, sizeof(verify_err));
        if (verify_proj) {
            free(verify_proj->style);
            free(verify_proj);
        }
        if (!verified) {
            gen_set_redacted_reason(fail_reason, sizeof(fail_reason),
                                    verify_err[0] ? verify_err : "Compiled template failed verification.",
                                    call_cfg.api_key);
            goto cleanup;
        }
    }

    printf("%s %s\n", ui_strings[23], template_path);
    if (!import_project(template_path, resolved)) {
        gen_set_redacted_reason(fail_reason, sizeof(fail_reason),
                                "Failed to import compiled template.",
                                call_cfg.api_key);
        goto cleanup;
    }

    total_tasks = project->task_count;
    result = 1;

cleanup:
    free(last_json);
    free(compiled);
    free(style);
    if (project) {
        free(project->style);
        free(project);
    }
    if (should_unload && call_cfg.kind == PROVIDER_OLLAMA) {
        provider_unload_model(&call_cfg);
    }

    if (result) {
        agent_report("completed", total_tasks, 0, NULL, 0, 0, 1, 0, "");
    } else {
        printf("%s\n", ui_strings[62]);
        if (file_exists(template_path)) printf("%s\n", template_path);
        agent_report("failed", 0, 0, NULL, 0, 0, 0, 1,
                     fail_reason[0] ? fail_reason : "Project generation failed.");
    }
    return result;
}

// Legacy Ollama entry point kept as a thin wrapper around generate_project_with_provider().
int generate_project(const char* model, const char* name, const char* project_path,
                     const char* description, int graphical) {
    ProviderConfig cfg;
    provider_config_init(&cfg, PROVIDER_OLLAMA);
    if (model && model[0]) {
        snprintf(cfg.model, sizeof(cfg.model), "%s", model);
    }
    cfg.keep_alive_seconds = GENERATOR_PLANNER_KEEP_ALIVE_SEC;
    return generate_project_with_provider(&cfg, name, project_path, description, graphical);
}

#endif