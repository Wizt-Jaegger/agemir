#include "agemir_api.h"
#include "projectLibraries/utils.h"
#include "projectLibraries/models.h"
#include "projectLibraries/project.h"
#include "projectLibraries/agent.h"
#include "projectLibraries/generator.h"

#if !defined(_WIN32)
#include <termios.h>
#endif

// ==========================================
//      Hardware Benchmark
// ==========================================
#define BENCHMARK_MODEL "qwen2.5-coder:1.5b"

#if OLLAMA_ENABLED
// The only interpolated value is a sample number. Both cmd.exe's C runtime
// argument parsing and the POSIX shell pass the escaped quotes through to curl.
double benchmark_sample(int sample) {
    char command[1024];
    snprintf(command, sizeof(command),
             "curl --noproxy \"*\" --fail --silent --show-error --max-time 180 "
             "http://127.0.0.1:11434/api/generate -H \"Content-Type: application/json\" "
             "--data-binary \"{\\\"model\\\":\\\"" BENCHMARK_MODEL "\\\","
             "\\\"prompt\\\":\\\"Sample %d. List the integers 1 through 500 separated by commas.\\\","
             "\\\"stream\\\":false,\\\"keep_alive\\\":\\\"5m\\\","
             "\\\"options\\\":{\\\"temperature\\\":0,\\\"seed\\\":42,"
             "\\\"num_ctx\\\":2048,\\\"num_predict\\\":128}}\"",
             sample);
    FILE *pipe = POPEN(command, "r");
    if (!pipe) return 0.0;

    char response[16384];
    size_t length = fread(response, 1, sizeof(response) - 1, pipe);
    int extra = fgetc(pipe);
    int failed = ferror(pipe);
    int status = PCLOSE(pipe);
    if (extra != EOF || failed || status != 0) return 0.0;
    response[length] = '\0';

    const char* count_field = strstr(response, "\"eval_count\"");
    const char* duration_field = strstr(response, "\"eval_duration\"");
    if (!count_field || !duration_field) return 0.0;

    long count = 0;
    long long duration = 0;
    if (sscanf(count_field, "\"eval_count\" : %ld", &count) != 1 || count != 128 ||
        sscanf(duration_field, "\"eval_duration\" : %lld", &duration) != 1 || duration <= 0) {
        return 0.0;
    }
    return (double)count * 1e9 / (double)duration;
}
#endif

int run_hardware_benchmark(void) {
    double eval_rate = 24.5;
#if OLLAMA_ENABLED
    const char* host = getenv("OLLAMA_HOST");
    if (host && *host && strcmp(host, "127.0.0.1:11434") != 0 &&
        strcmp(host, "http://127.0.0.1:11434") != 0 &&
        strcmp(host, "localhost:11434") != 0 && strcmp(host, "http://localhost:11434") != 0) {
        printf("The hardware benchmark requires Ollama on 127.0.0.1:11434.\n");
        return 0;
    }
    if (!ensure_ollama_ready()) return 0;
    printf("%s %s\n", ui_strings[6], BENCHMARK_MODEL);
    if (!ensure_model(BENCHMARK_MODEL)) return 0;

    printf("%s\n", ui_strings[7]);
    {
        int status = system("ollama --version");
        (void)status;
    }
    printf("Model: %s | Context: 2048 | Output: 128 tokens per sample\n", BENCHMARK_MODEL);
    double rates[3];
    int valid = benchmark_sample(0) > 0.0;
    if (valid) {
        int status = system("ollama ps");
        (void)status;
    }
    for (int i = 0; valid && i < 3; i++) {
        rates[i] = benchmark_sample(i + 1);
        valid = rates[i] > 0.0;
        if (valid) printf("Sample %d: %.2f output tokens/sec\n", i + 1, rates[i]);
    }
    unload_model(BENCHMARK_MODEL);
    if (!valid) {
        printf("%s benchmark needs curl and a complete 128-token response for each sample.\n", ui_strings[55]);
        return 0;
    }

    // Median of three warm decode runs, excluding model load and prompt evaluation.
    if (rates[0] > rates[1]) {
        double swap = rates[0];
        rates[0] = rates[1];
        rates[1] = swap;
    }
    eval_rate = rates[2] < rates[0] ? rates[0] : rates[2] > rates[1] ? rates[1] : rates[2];
#endif

    int tokens_per_sec = (int)(eval_rate + 0.5);
    if (tokens_per_sec < 1) tokens_per_sec = 1;
    long ram_mb = total_ram_mb();
    printf("%s %.2f output tokens/sec | RAM: %ld MB\n", ui_strings[8], eval_rate, ram_mb);
    printf("%s %s\n", ui_strings[19], recommended_model(tokens_per_sec, ram_mb));

#if OLLAMA_ENABLED
    config_set_int("benchmark_v2", tokens_per_sec);
#endif
    return tokens_per_sec;
}

// ==========================================
//      Startup Checks
// ==========================================
// Returns 1-5, or 0 when the user cancels (only if allow_cancel is set).
int prompt_language(int allow_cancel) {
    int lang = -1;

    while (lang < 1 || lang > 5) {
        clean_screen();
        printf("--- Agemir (%s) ---\n", OS_NAME);
        printf("Please select a language / Seleccione un idioma / Choisissez une langue:\n\n");
        printf("\t1. English\n\t2. Español\n\t3. Français\n\t4. Deutsch\n\t5. 日本語\n");
        if (allow_cancel) printf("\t0. %s\n", ui_strings[40]);
        printf("\tSelection: ");

        lang = read_int();
        if (allow_cancel && lang == 0) return 0;
    }
    return lang;
}

int get_or_prompt_language(void) {
    int lang = config_get_int("language", 0);
    if (lang >= 1 && lang <= 5) {
        return lang;
    }

    lang = prompt_language(0);
    config_set_int("language", lang);
    return lang;
}

void get_or_prompt_username(void) {
    if (config_get("username", username, sizeof(username))) {
        return;
    }

    while (username[0] == '\0') {
        printf("%s ", ui_strings[16]);
        read_line(username, sizeof(username));
    }
    config_set("username", username);
}

// ==========================================
//      Provider Configuration Helpers
// ==========================================
static void agemir_wipe_memory(void* ptr, size_t len) {
    volatile unsigned char* p = (volatile unsigned char*)ptr;
    while (len-- > 0) *p++ = 0;
}

static ProviderKind agemir_active_provider_kind(void) {
    char name[32];
    ProviderKind kind = PROVIDER_OLLAMA;
    if (config_get("provider", name, sizeof(name)) &&
        provider_kind_from_name(name, &kind)) {
        return kind;
    }
    return PROVIDER_OLLAMA;
}

static int agemir_provider_scoped_key(ProviderKind kind, const char* suffix,
                                      char* out, size_t out_size) {
    if (kind == PROVIDER_OLLAMA || !suffix || !out || out_size == 0) return 0;
    int written = snprintf(out, out_size, "%s_%s", provider_kind_name(kind), suffix);
    return written > 0 && (size_t)written < out_size;
}

static int agemir_is_valid_api_base_url(const char* url) {
    if (!url) return 0;
    if (url[0] == '\0') return 1;
    size_t len = strlen(url);
    if (len >= 256) return 0;
    size_t scheme_len = 0;
    if (provider_starts_with_ci(url, "https://")) {
        scheme_len = 8;
    } else if (provider_starts_with_ci(url, "http://")) {
        scheme_len = 7;
    } else {
        return 0;
    }
    if (len <= scheme_len) return 0;
    for (size_t i = 0; i < len; i++) {
        if (isspace((unsigned char)url[i])) return 0;
    }
    return 1;
}

static void agemir_build_provider_config(ProviderConfig* cfg, const char* model) {
    ProviderKind kind = agemir_active_provider_kind();
    provider_config_init(cfg, kind);
    if (kind != PROVIDER_OLLAMA) {
        cfg->base_url[0] = '\0';
        char url_key[64];
        if (agemir_provider_scoped_key(kind, "api_base_url", url_key, sizeof(url_key))) {
            config_get(url_key, cfg->base_url, sizeof(cfg->base_url));
        }
        provider_resolve_api_key(kind, cfg->api_key, sizeof(cfg->api_key));
    }
    if (model && model[0]) {
        snprintf(cfg->model, sizeof(cfg->model), "%s", model);
    }
}

static void agemir_resolve_provider_model(ProviderKind kind, int benchmark_rate,
                                          char* out, size_t out_size, int* is_auto) {
    if (!out || out_size == 0) return;
    out[0] = '\0';
    if (kind == PROVIDER_OLLAMA) {
        int effective_rate = benchmark_rate > 0 ? benchmark_rate : 24;
        current_model(effective_rate, total_ram_mb(), out, out_size, is_auto);
        return;
    }
    char model_key[64];
    if (agemir_provider_scoped_key(kind, "api_model", model_key, sizeof(model_key)) &&
        config_get(model_key, out, out_size)) {
        if (is_auto) *is_auto = 0;
    } else {
        snprintf(out, out_size, "%s", provider_default_model(kind));
        if (is_auto) *is_auto = 1;
    }
}

// ==========================================
//      Settings
// ==========================================
void change_name(void) {
    char name[64];
    printf("%s ", ui_strings[16]);
    read_line(name, sizeof(name));

    char* trimmed = trim(name);
    if (trimmed[0] == '\0') return;

    snprintf(username, sizeof(username), "%s", trimmed);
    config_set("username", username);
    printf("%s\n", ui_strings[46]);
}

void change_language(void) {
    int lang = prompt_language(1);
    if (lang == 0) return;

    config_set_int("language", lang);
    load_language(lang);
    printf("%s\n", ui_strings[46]);
}

void change_model(int benchmark_tps) {
    long ram_mb = total_ram_mb();

    printf("\n%s\n", ui_strings[63]);
    printf("\tRAM: %ld MB | benchmark: %d tokens/sec\n\n", ram_mb, benchmark_tps);
    printf("\t1. %s: %s\n", ui_strings[43], recommended_model(benchmark_tps, ram_mb));
    for (int i = 0; i < catalog_count; i++) {
        const ModelInfo* model = &catalog[i];
        printf("\t%d. [%s] %s (needs %d GB, ~%.1f tokens/sec) %s\n", i + 2,
               model_fits(model, ram_mb) ? "OK" : "X", model->tag, model->min_ram_gb,
               estimated_speed(benchmark_tps, model), model->note);
    }
    printf("\t%d. %s\n", catalog_count + 2, ui_strings[44]);
    printf("\t%s ", ui_strings[4]);

    int choice = read_int();
    if (choice == 1) {
        config_set("model", "auto");
        printf("%s\n", ui_strings[46]);
    } else if (choice >= 2 && choice < catalog_count + 2) {
        config_set("model", catalog[choice - 2].tag);
        printf("%s\n", ui_strings[46]);
    } else if (choice == catalog_count + 2) {
        char tag[64];
        printf("%s ", ui_strings[45]);
        read_line(tag, sizeof(tag));
        if (trim(tag)[0] != '\0') {
            config_set("model", trim(tag));
            printf("%s\n", ui_strings[46]);
        }
    } else {
        printf("%s\n", ui_strings[20]);
    }
}

static int read_line_strict_raw(char* buffer, size_t size, int* got_eof) {
    if (got_eof) *got_eof = 0;
    if (!buffer || size == 0) return 0;
    if (!fgets(buffer, (int)size, stdin)) {
        if (got_eof) *got_eof = 1;
        buffer[0] = '\0';
        return 0;
    }
    size_t len = strcspn(buffer, "\r\n");
    if (buffer[len] != '\0') {
        buffer[len] = '\0';
        return 1;
    }
    if (!feof(stdin)) {
        int ch = fgetc(stdin);
        if (ch != '\n' && ch != EOF) {
            while ((ch = fgetc(stdin)) != '\n' && ch != EOF) {}
            buffer[0] = '\0';
            return 0;
        }
    }
    return 1;
}

static int read_line_strict(char* buffer, size_t size) {
    int got_eof = 0;
    int ok = read_line_strict_raw(buffer, size, &got_eof);
    if (got_eof) {
        exit(EXIT_SUCCESS);
    }
    return ok;
}

static int read_secret_line_strict(char* buffer, size_t size) {
    int got_eof = 0;
    int ok = 0;
#if defined(_WIN32)
    HANDLE h_in = GetStdHandle(STD_INPUT_HANDLE);
    DWORD old_mode = 0;
    int restored = 0;
    if (h_in != INVALID_HANDLE_VALUE && GetConsoleMode(h_in, &old_mode)) {
        if (SetConsoleMode(h_in, old_mode & ~ENABLE_ECHO_INPUT)) {
            restored = 1;
        }
    }
    ok = read_line_strict_raw(buffer, size, &got_eof);
    if (restored) {
        SetConsoleMode(h_in, old_mode);
        printf("\n");
        fflush(stdout);
    }
#else
    struct termios old_tio;
    int restored = 0;
    if (isatty(fileno(stdin)) && tcgetattr(fileno(stdin), &old_tio) == 0) {
        struct termios new_tio = old_tio;
        new_tio.c_lflag &= ~(tcflag_t)ECHO;
        if (tcsetattr(fileno(stdin), TCSANOW, &new_tio) == 0) {
            restored = 1;
        }
    }
    ok = read_line_strict_raw(buffer, size, &got_eof);
    if (restored) {
        tcsetattr(fileno(stdin), TCSANOW, &old_tio);
        printf("\n");
        fflush(stdout);
    }
#endif
    if (got_eof) {
        exit(EXIT_SUCCESS);
    }
    return ok;
}

void configure_provider(int benchmark_tps) {
    int choice = -1;

    while (choice != 0) {
        ProviderKind kind = agemir_active_provider_kind();
        char base_url[256] = "";
        char api_model[128] = "";
        int key_set = 0;

        if (kind != PROVIDER_OLLAMA) {
            char key_name[64];
            if (agemir_provider_scoped_key(kind, "api_base_url", key_name, sizeof(key_name))) {
                config_get(key_name, base_url, sizeof(base_url));
            }
            if (agemir_provider_scoped_key(kind, "api_model", key_name, sizeof(key_name))) {
                config_get(key_name, api_model, sizeof(api_model));
            }
            char tmp_key[256];
            key_set = provider_resolve_api_key(kind, tmp_key, sizeof(tmp_key));
            agemir_wipe_memory(tmp_key, sizeof(tmp_key));
        }

        clean_screen();
        printf("--- Provider & API ---\n\n");
        printf("\tActive provider: %s\n", provider_kind_name(kind));
        if (kind != PROVIDER_OLLAMA) {
            printf("\tAPI base URL:    %s\n", base_url[0] ? base_url : "(default)");
            printf("\tAPI model:       %s\n",
                   api_model[0] ? api_model : provider_default_model(kind));
            printf("\tAPI key:         %s\n", key_set ? "Key configured" : "No key set");
        }
        printf("\n");
        printf("\t1. Select provider (ollama, gemini, openai, anthropic)\n");
        printf("\t2. Set API base URL (online providers; blank resets to default)\n");
        printf("\t3. Set API model (online providers; blank resets to default)\n");
        printf("\t4. Set/clear API key (online providers; blank clears stored key)\n");
        printf("\t5. Test connection\n");
        printf("\t0. %s\n", ui_strings[40]);
        printf("\t%s ", ui_strings[4]);
        choice = read_int();

        if (choice == 1) {
            char name[32];
            ProviderKind selected = PROVIDER_OLLAMA;
            printf("Provider (ollama/gemini/openai/anthropic): ");
            read_line(name, sizeof(name));
            if (provider_kind_from_name(trim(name), &selected)) {
                config_set("provider", provider_kind_name(selected));
                printf("%s\n", ui_strings[46]);
            } else {
                printf("%s\n", ui_strings[20]);
            }
            wait_for_enter();
        } else if (choice == 2) {
            if (kind == PROVIDER_OLLAMA) {
                printf("API base URL is only configurable for online providers.\n");
            } else {
                char input[256];
                char key_name[64];
                printf("API base URL (blank for default): ");
                if (!read_line_strict(input, sizeof(input))) {
                    printf("Invalid URL. Input is too long (max 255 bytes).\n");
                } else {
                    char* trimmed = trim(input);
                    if (agemir_is_valid_api_base_url(trimmed) &&
                        agemir_provider_scoped_key(kind, "api_base_url", key_name, sizeof(key_name))) {
                        config_set(key_name, trimmed);
                        printf("%s\n", ui_strings[46]);
                    } else {
                        printf("Invalid URL. Use http:// or https:// without spaces.\n");
                    }
                }
            }
            wait_for_enter();
        } else if (choice == 3) {
            if (kind == PROVIDER_OLLAMA) {
                printf("API model is only configurable for online providers.\n");
            } else {
                char input[128];
                char key_name[64];
                printf("API model (blank for default): ");
                if (!read_line_strict(input, sizeof(input))) {
                    printf("Invalid model name. Input is too long (max 127 bytes).\n");
                } else {
                    char* trimmed = trim(input);
                    if (strlen(trimmed) < 128 && !strpbrk(trimmed, "\r\n") &&
                        agemir_provider_scoped_key(kind, "api_model", key_name, sizeof(key_name))) {
                        config_set(key_name, trimmed);
                        printf("%s\n", ui_strings[46]);
                    } else {
                        printf("Invalid model name.\n");
                    }
                }
            }
            wait_for_enter();
        } else if (choice == 4) {
            if (kind == PROVIDER_OLLAMA) {
                printf("API key is only configurable for online providers.\n");
            } else {
                char key_input[260];
                printf("Enter API key (blank clears stored key; never printed): ");
                if (!read_secret_line_strict(key_input, sizeof(key_input))) {
                    printf("API key is too long (max 255 bytes).\n");
                } else {
                    char* trimmed = trim(key_input);
                    if (strlen(trimmed) < 256 && !strpbrk(trimmed, "\r\n") &&
                        provider_store_api_key(kind, trimmed)) {
                        printf("%s\n", trimmed[0] ? "Key saved." : "Key cleared.");
                    } else {
                        printf("Could not update API key.\n");
                    }
                }
                agemir_wipe_memory(key_input, sizeof(key_input));
            }
            wait_for_enter();
        } else if (choice == 5) {
            char probe_model[128];
            int probe_auto = 0;
            agemir_resolve_provider_model(kind, benchmark_tps, probe_model,
                                          sizeof(probe_model), &probe_auto);
            ProviderConfig cfg;
            agemir_build_provider_config(&cfg, probe_model);
            cfg.max_output_tokens = 16;
            cfg.timeout_seconds = 30;
            ProviderRequest req = {
                "You are a connectivity check. Reply briefly.",
                "Reply with OK",
                NULL,
                NULL,
                "connectivity_check",
                16
            };
            ProviderResponse resp;
            printf("Testing %s (%s)...\n", provider_kind_name(kind), cfg.model);
            if (provider_complete(&cfg, &req, &resp) && resp.ok) {
                printf("Connection OK.\n");
            } else {
                char redacted[512];
                provider_copy_redacted_snippet(
                    resp.error[0] ? resp.error : "Connectivity check failed.",
                    redacted, sizeof(redacted), cfg.api_key);
                printf("Connection failed: %s\n", redacted);
            }
            provider_response_free(&resp);
            agemir_wipe_memory(&cfg, sizeof(cfg));
            wait_for_enter();
        } else if (choice != 0) {
            printf("%s\n", ui_strings[20]);
            wait_for_enter();
        }
    }
}

void settings_menu(int benchmark_tps) {
    int choice = -1;

    while (choice != 0) {
        ProviderKind kind = agemir_active_provider_kind();
        char model[128];
        int is_auto = 0;
        agemir_resolve_provider_model(kind, benchmark_tps, model, sizeof(model), &is_auto);

        clean_screen();
        printf("%s\n\n", ui_strings[36]);
        printf("\t%s %s\n", ui_strings[41], username);
        printf("\tProvider: %s\n", provider_kind_name(kind));
        printf("\t%s %s%s\n\n", ui_strings[42], model, is_auto ? " (auto)" : "");
        printf("\t%s\n\t%s\n\t%s\n\t4. Provider & API\n\t%s\n",
               ui_strings[37], ui_strings[38], ui_strings[39], ui_strings[40]);
        printf("\t%s ", ui_strings[4]);
        choice = read_int();

        if (choice == 1) {
            change_name();
            wait_for_enter();
        } else if (choice == 2) {
            change_language();
            wait_for_enter();
        } else if (choice == 3) {
            change_model(benchmark_tps);
            wait_for_enter();
        } else if (choice == 4) {
            configure_provider(benchmark_tps);
        } else if (choice != 0) {
            printf("%s\n", ui_strings[20]);
            wait_for_enter();
        }
    }
}

// ==========================================
//      Menu Actions
// ==========================================
void generate_template(void) {
    if (file_exists(TEMPLATE_OUTPUT)) {
        printf("%s %s\n", ui_strings[24], TEMPLATE_OUTPUT);
    } else if (copy_file(TEMPLATE_SOURCE, TEMPLATE_OUTPUT)) {
        printf("%s %s\n", ui_strings[23], TEMPLATE_OUTPUT);
    } else {
        printf("%s could not read %s\n", ui_strings[27], TEMPLATE_SOURCE);
        return;
    }
    printf("%s\n", ui_strings[25]);
}

void import_template(void) {
    char template_path[512];
    char project_path[512];

    printf("%s ", ui_strings[26]);
    read_line(template_path, sizeof(template_path));
    printf("%s ", ui_strings[5]);
    read_line(project_path, sizeof(project_path));

    if (template_path[0] == '\0' || project_path[0] == '\0') {
        printf("%s\n", ui_strings[20]);
    } else {
        import_project(template_path, project_path);
    }
}

int select_project(char* name, size_t name_size, char* path, size_t path_size) {
    int count = config_project_count();

    printf("%s\n", ui_strings[21]);
    for (int i = 1; i <= count; i++) {
        config_project_at(i, name, name_size, path, path_size);
        printf("\t%d. %s (%s)\n", i, name, path);
    }

    printf("\t%s ", ui_strings[4]);
    return config_project_at(read_int(), name, name_size, path, path_size);
}

void print_selected_model(const char* model, int is_auto) {
    printf("%s %s\n", is_auto ? ui_strings[19] : ui_strings[42], model);
}

void handle_run_agent(const char* model, int is_auto) {
    char name[64];
    char path[512];

    if (!select_project(name, sizeof(name), path, sizeof(path))) {
        printf("%s\n", ui_strings[20]);
        return;
    }

    print_selected_model(model, is_auto);
    ProviderConfig cfg;
    agemir_build_provider_config(&cfg, model);
    run_agent_with_provider(&cfg, path);
    agemir_wipe_memory(&cfg, sizeof(cfg));
}

void handle_generate(const char* model, int is_auto, int benchmark_rate) {
    char name[64];
    char project_path[512];
    char description[MAX_DESCRIPTION_BYTES];

    printf("%s ", ui_strings[58]);
    read_line(name, sizeof(name));
    if (!is_valid_name(name)) {
        printf("%s\n", ui_strings[20]);
        return;
    }

    printf("%s ", ui_strings[5]);
    read_line(project_path, sizeof(project_path));
    if (project_path[0] == '\0') {
        printf("%s\n", ui_strings[20]);
        return;
    }

    printf("%s\n", ui_strings[59]);
    read_description(description, sizeof(description));
    if (description[0] == '\0') {
        printf("%s\n", ui_strings[20]);
        return;
    }

    int graphical = ask_yes_no(ui_strings[60]);
    ProviderKind active_kind = agemir_active_provider_kind();
    if (active_kind == PROVIDER_OLLAMA && is_auto &&
        total_ram_mb() >= 12 * 1024 && benchmark_rate >= 10) {
        model = "qwen2.5-coder:7b";
    }
    print_selected_model(model, is_auto);
    printf("%s\n", ui_strings[61]);
    ProviderConfig cfg;
    agemir_build_provider_config(&cfg, model);
    generate_project_with_provider(&cfg, name, project_path, description, graphical);
    agemir_wipe_memory(&cfg, sizeof(cfg));
}

// ==========================================
//      Main Entry
// ==========================================
int agemir_cli_main(void) {
    load_language(get_or_prompt_language());
    get_or_prompt_username();
    load_model_catalog();
    ProviderKind active_kind = agemir_active_provider_kind();
    int benchmark_rate = config_get_int("benchmark_v2", -1);
    if (benchmark_rate < 0 && active_kind == PROVIDER_OLLAMA) {
        benchmark_rate = run_hardware_benchmark();
        wait_for_enter();
    }

    int choice = -1;
    while (choice != 0) {
        int has_projects = config_project_count() > 0;
        char model[128];
        int is_auto = 0;
        active_kind = agemir_active_provider_kind();
        agemir_resolve_provider_model(active_kind, benchmark_rate, model,
                                      sizeof(model), &is_auto);

        project_title();
#if !OLLAMA_ENABLED
        printf("*** SIMULATION MODE: no model is called and nothing is verified. "
               "Compile with -DOLLAMA_ENABLED=1 for real runs. ***\n\n");
#endif
        if (has_projects) printf("\t%s\n", ui_strings[1]);
        printf("\t%s\n", ui_strings[2]);
        printf("\t%s\n", ui_strings[3]);
        printf("\t%s\n", ui_strings[22]);
        printf("\t%s\n", ui_strings[34]);
        printf("\t%s\n", ui_strings[35]);
        printf("\t%s\n", ui_strings[15]);
        printf("\t%s ", ui_strings[4]);
        choice = read_int();

        if (choice == 1 && has_projects) {
            handle_run_agent(model, is_auto);
            wait_for_enter();
        } else if (choice == 2) {
            generate_template();
            wait_for_enter();
        } else if (choice == 3) {
            int rate = run_hardware_benchmark();
            if (rate > 0) benchmark_rate = rate;
            wait_for_enter();
        } else if (choice == 4) {
            import_template();
            wait_for_enter();
        } else if (choice == 5) {
            handle_generate(model, is_auto, benchmark_rate);
            wait_for_enter();
        } else if (choice == 6) {
            settings_menu(benchmark_rate);
        } else if (choice != 0) {
            printf("%s\n", ui_strings[20]);
            wait_for_enter();
        }
    }

    printf("\n%s %s!\n", ui_strings[18], username);
    return 0;
}

#ifndef AGEMIR_NO_MAIN
int main(void) {
    return agemir_cli_main();
}
#endif
