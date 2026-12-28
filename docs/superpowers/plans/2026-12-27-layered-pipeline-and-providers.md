# Agemir Layered Pipeline & Unified Provider Architecture Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Replace Agemir's single-pass `ollama run` template generator and 4 KB whole-file builder with a multi-stage JSON-Schema-driven C11 pipeline backed by a unified local/online HTTP provider layer (Ollama default + Gemini, OpenAI-compatible, Anthropic), wired cleanly through `agemir_api.h`, the CLI, and a reformatted GTK4 UI.

**Architecture:** Vendored MIT `cJSON` and `libcurl` underpin a single C11 provider interface (`provider.h`) with identical JSON Schema structured-output contracts across all four backends and a mock transport hook for deterministic offline testing. Planning runs in four validated stages (Host Env Probe → Spec → Architecture → Tasks → Deterministic C Validator/Repair → Template Compiler) and building adds parent-dir scaffolding, project file-tree context, raised configurable budgets, warm retries with single unload, rolling retry memory, fixed attempt logs, and truncation-safe edit mode.

**Tech Stack:** C11 (`gcc`), C++17 (`g++`), Meson 1.x + Ninja, GNU Make (C-only fallback), `libcurl`, vendored MIT `cJSON`, `gtkmm-4.0 >= 4.10`, `libadwaita-1 >= 1.4`, `gio-2.0`.

**Spec:** [docs/superpowers/specs/2026-12-27-layered-pipeline-and-providers-design.md](../specs/2026-12-27-layered-pipeline-and-providers-design.md)

## Global Constraints

- C11 (`c_std=c11`), C++17 (`cpp_std=c++17`), Meson `warning_level=3` and `werror=true`; Makefile `-O3 -Wall -Wextra -Werror`.
- Single C core translation unit: `Agemir.c` is the standalone CLI; `agemir_api.c` includes `Agemir.c` with `#define AGEMIR_NO_MAIN`. Never link both into one binary.
- Preserve `#if defined(_WIN32)`, `#elif defined(__APPLE__)`, and POSIX branches in `projectLibraries/`.
- Preserve `AGEMIR_RESOURCE_DIR` and `AGEMIR_CONFIG_FILE` overrides, plus `AGEMIR_CREDENTIALS_FILE` for secret storage.
- Never leak API keys into stdout, stderr, `argv`, logs, project directories, error buffers, `progress_state.txt`, or `agemir_runtime_get_setting("api_key", ...)`.
- Offline-first default: `provider` defaults to `"ollama"`; online APIs never run unless explicitly selected.
- Preserve `OLLAMA_ENABLED=0` simulation mode: without a mock transport hook, online calls fail cleanly and `generate_project()` imports `EXAMPLE_TEMPLATE_PATH` directly.
- Keep GTK callbacks strictly behind `agemir_api.h` opaque handles and value snapshots; no web technologies, no Python/Node sidecars, no external AI CLIs.
- Gemini Interactions API: **do NOT send** `temperature`, `top_p`, or `top_k`. Anthropic Messages API: **do NOT send** `temperature` or deprecated `output_format`.
- `MAX_STYLE_BYTES = 8192`; `selected_model` buffer in `agemir_runtime_execute()` is `128` bytes; provider settings `api_model` and `api_base_url` are stored per online provider (`<provider>_api_model`, `<provider>_api_base_url`).

## Review Focus

1. **Malformed or non-UTF8 / empty HTTP responses (HTTP 200 with `{}` or truncated JSON, HTTP 429/500 with provider error echoing auth header):** `provider_complete()` must fail cleanly with `ok = 0`, redact secrets, and never crash or return dangling pointers. *(Pinned in Task 2: `test_provider_http_errors_and_redaction`.)*
2. **Duplicate `find` snippet or truncated input file during edit mode:** `apply_structured_edits()` must reject ambiguous (`count != 1`) snippets without partially mutating the file, and `execute_file_task()` must reject `mode: "full"` and full-file fallback whenever the input file exceeded `max_file_bytes`. *(Pinned in Task 5: `test_edit_mode_ambiguous_and_truncated_file`.)*
3. **Switching between OpenAI-compatible (with custom URL/model) and Gemini/Anthropic/Ollama:** Keys and `<provider>_api_model` / `<provider>_api_base_url` must remain isolated per provider so an OpenRouter URL never leaks to Gemini or Anthropic. *(Pinned in Task 6: `test_api_provider_settings_isolation`.)*
4. **Stage 1/2 validation errors (`objectives` empty, unsafe `files[].path`, `style_contract` > 8192 bytes) vs. Stage 3 errors (forward `READS`, missing final `RUN`):** Stage 1 and 2 must repair with their own schemas (`SPEC_SCHEMA` / `ARCHITECTURE_SCHEMA`), never `TASKS_SCHEMA`. *(Pinned in Task 4: `test_planner_repairs_stage1_and_stage2_with_own_schemas`.)*
5. **Simultaneous evaluation of two resource-path macros in one call (e.g., `printf("%s %s", TEMPLATE_SOURCE, MODELS_PATH)`) or `PATH` containing nonexistent/non-executable entries:** Both paths must remain distinct without aliasing, and `env_probe_collect()` must ignore non-executable files in `PATH`. *(Pinned in Task 0: `test_resource_path_no_aliasing` and Task 1: `test_env_probe_ignores_non_executable`.)*

---

## File Structure

| File | Action | Responsibility |
| --- | --- | --- |
| `third_party/cjson/cJSON.h`, `third_party/cjson/cJSON.c`, `third_party/cjson/LICENSE` | Create | Vendored MIT ANSI C JSON parser/builder |
| `meson.build`, `Makefile` | Modify | Link `libcurl` + `cJSON`, register new unit tests |
| `projectLibraries/utils.h` | Modify | Fix `agemir_resource_path()` static buffer aliasing; add `agemir_config_path_buf()` and `agemir_credentials_path_buf()` |
| `projectLibraries/env_probe.h` | Create | Layer 0 OS & host toolchain detector + prompt formatter |
| `projectLibraries/provider.h` | Create | Layer 1 unified HTTP+JSON provider (Ollama, Gemini, OpenAI, Anthropic), `0600` credentials store, secret redaction, mock transport hook |
| `projectLibraries/planner_schemas.h` | Create | Draft-07 JSON Schema strings for Stages 1–3 and `EDIT_OR_FULL_SCHEMA` |
| `projectLibraries/project.h` | Modify | Add `ProjectSpec`, `PlannedFile`, `validate_generated_plan_collect_errors()`, `compile_project_to_template()` |
| `projectLibraries/generator.h` | Modify | Replace 1-shot DSL generator with Stages 0–4 schema-driven pipeline + per-stage repair + `OLLAMA_ENABLED=0` bypass |
| `projectLibraries/agent.h` | Modify | Provider routing, warm retries + single unload, parent-dir scaffolding, `list_project_files()`, line-boundary truncation, rolling retry memory, fixed verify log, truncation-safe edit mode |
| `agemir_api.h`, `agemir_api.c` | Modify | Provider/API settings keys (write-only `api_key`, `api_key_set`), 128-byte model resolution precedence, `agemir_runtime_test_provider()` |
| `Agemir.c` | Modify | Settings option `4. Provider & API`; skip forced local benchmark when online provider is active |
| `ui/main_window.hpp`, `ui/main_window.cpp`, `ui/agemir.css` | Modify | Clean multi-line C++17 reformat; Provider settings UI (`Gtk::PasswordEntry`, Test Connection); friendly labels for planning/building phases |
| `tests/test_env_probe.c` | Create | Unit tests for Layer 0 |
| `tests/test_provider.c` | Create | Unit tests for Layer 1 (all 4 providers, fallback, errors, redaction, `0600` perms) |
| `tests/test_layered_planner.c` | Create | Unit tests for Layer 2 (schemas, validator, compiler, multi-stage repair, cross-provider parity) |
| `tests/test_layered_builder.c` | Create | Unit tests for Layer 3 (scaffolding, tree, warm retries, retry memory, attempt logs, edit mode) |
| `tests/api_smoke.c`, `tests/api_simulation_smoke.c` | Modify | Add resource-path aliasing check, provider settings isolation, write-only `api_key`, simulation online failure check |
| `tests/live_ollama_smoke.sh` | Create | Opt-in live local Ollama smoke (skips gracefully when daemon/model unavailable) |
| `packaging/README.md`, `packaging/windows/build.sh`, `README.md` | Modify | Document `libcurl` dependency, updated Meson build, layered pipeline, and online provider setup |

---

### Task 0: Stale Build Cleanup, Resource Path Fix, Vendor `cJSON`, and Wire `libcurl`

**Files:**
- Create: `third_party/cjson/cJSON.h`, `third_party/cjson/cJSON.c`, `third_party/cjson/LICENSE`
- Modify: `projectLibraries/utils.h:57-81`
- Modify: `meson.build:1-40`
- Modify: `Makefile:1-43`
- Modify: `tests/api_smoke.c`

**Interfaces:**
- Produces:
  - `void agemir_resource_path_buf(const char *relative_path, char *out, size_t size);`
  - `void agemir_config_path_buf(char *out, size_t size);`
  - `void agemir_credentials_path_buf(char *out, size_t size);` (honors `AGEMIR_CREDENTIALS_FILE`, else sibling `credentials.txt` in the same directory as `config.txt`)
  - Safe non-aliasing `agemir_resource_path()` using a `_Thread_local` 4-slot ring buffer (`char ring[4][512]`).
  - `cJSON` compiled cleanly as part of Meson `libagemir-core.a` / `agemir-cli` and Makefile targets (with `-Wno-unused-parameter` or clean upstream cJSON 1.7.18+ flags only on the vendored TU if needed—never weaken warnings on Agemir's own files).
  - `curl_dep = dependency('libcurl')` in `meson.build` and `-lcurl` in `Makefile`.

- [ ] **Step 1: Remove stale build dirs & confirm `libcurl` is installed**
  Run: `rm -rf build build-ui build-meson build-appimage && pkg-config --modversion libcurl`
  Expected: `libcurl` prints its version (if missing, STOP and ask the user to run `sudo dnf install -y libcurl-devel`).

- [ ] **Step 2: Add failing aliasing test `test_resource_path_no_aliasing` in `tests/api_smoke.c`**
  Assert that calling `agemir_resource_path("a.txt")` and `agemir_resource_path("b.txt")` as two arguments to `snprintf` yields distinct substrings containing `"a.txt"` and `"b.txt"`, and that `agemir_credentials_path_buf()` returns `<dir>/credentials.txt` when `AGEMIR_CONFIG_FILE=/tmp/x/config.txt` and respects `AGEMIR_CREDENTIALS_FILE` when set.

- [ ] **Step 3: Run test to verify it fails**
  Run: `meson setup build . && meson compile -C build && meson test -C build --print-errorlogs`
  Expected: FAIL (compile error for missing `agemir_credentials_path_buf` or runtime assertion failure on aliasing).

- [ ] **Step 4: Vendor `cJSON`, update `utils.h`, `meson.build`, and `Makefile`**
  - Add `cJSON.h`, `cJSON.c`, `LICENSE` under `third_party/cjson/` (MIT license, zero edits to upstream logic).
  - Implement `agemir_resource_path_buf()`, `agemir_config_path_buf()`, `agemir_credentials_path_buf()`, and `_Thread_local` 4-slot ring buffer in `agemir_resource_path()` (preserving `AGEMIR_RESOURCE_DIR`, `AGEMIR_CONFIG_FILE`, and Windows `\` separator handling).
  - Add `cjson_dep` / static library target and `libcurl` dependency in `meson.build` and `Makefile`.

- [ ] **Step 5: Run full verification gate**
  Run: `meson compile -C build && meson test -C build --print-errorlogs && make clean && make all test-api && git diff --check`
  Expected: All Meson targets compile cleanly under `warning_level=3, werror=true`; `api-smoke`, `api-simulation-smoke`, and Make `test-api` PASS.

- [ ] **Step 6: Commit**
  Run: `git add third_party/cjson meson.build Makefile projectLibraries/utils.h tests/api_smoke.c && git commit -m "build: vendor cJSON, link libcurl, and fix resource path aliasing"`

---

### Task 1: Layer 0 — Host Environment Probe (`projectLibraries/env_probe.h`)

**Files:**
- Create: `projectLibraries/env_probe.h`
- Create: `tests/test_env_probe.c`
- Modify: `meson.build` (register `test-env-probe`)

**Interfaces:**
- Consumes: `utils.h` (`OS_NAME`, `file_exists`)
- Produces:
  - `typedef struct EnvToolStatus { const char *name; int available; } EnvToolStatus;`
  - `typedef struct EnvProbeInfo { char os_name[32]; EnvToolStatus tools[16]; size_t tool_count; } EnvProbeInfo;`
  - `void env_probe_collect(EnvProbeInfo *info);` (probes `python3`, `python`, `gcc`, `g++`, `clang`, `make`, `meson`, `ninja`, `node`, `npm`, `cargo`, `go`, `git`, `sh`, `bash`, `curl` by scanning `PATH` entries for executable regular files on POSIX, or `PATHEXT` files on Windows—zero shell invocations)
  - `int env_probe_has_tool(const EnvProbeInfo *info, const char *name);`
  - `int env_probe_format_prompt(const EnvProbeInfo *info, char *out, size_t size);` (writes compact OS + `Available tools:` + `Missing tools:` block; returns bytes written or `-1` on invalid args/buffer too small)

- [ ] **Step 1: Write failing tests in `tests/test_env_probe.c`**
  - `test_env_probe_detects_present_and_missing`: Create temp dir with executable `python3` and `gcc` (`chmod 0755`), set `PATH` to that temp dir, assert `env_probe_has_tool(&info, "python3") == 1`, `gcc == 1`, `node == 0`, and `env_probe_format_prompt()` contains OS, `python3`, and lists `node` under missing.
  - `test_env_probe_ignores_non_executable`: Place a non-executable `cargo` (`chmod 0644`) and a subdirectory named `go` in the temp `PATH`, assert `env_probe_has_tool(&info, "cargo") == 0` and `"go" == 0`.
  - `test_env_probe_small_buffer_fails_cleanly`: Assert `env_probe_format_prompt(&info, buf, 4) < 0` and `buf` remains NUL-terminated.

- [ ] **Step 2: Run test to verify it fails**
  Register `test-env-probe` in `meson.build` and run: `meson test -C build test-env-probe --print-errorlogs`
  Expected: FAIL (`env_probe.h` not found).

- [ ] **Step 3: Implement `projectLibraries/env_probe.h`**
  Implement `env_probe_collect()`, `env_probe_has_tool()`, and `env_probe_format_prompt()` cleanly in C11 with POSIX `stat` + `access(..., X_OK)` (checking `S_ISREG`) and `#if defined(_WIN32)` branch checking `PATHEXT` via `GetFileAttributesA` / `_access`.

- [ ] **Step 4: Run verification gate**
  Run: `meson compile -C build && meson test -C build --print-errorlogs && make all test-api && git diff --check`
  Expected: All tests PASS (including `test-env-probe`).

- [ ] **Step 5: Commit**
  Run: `git add projectLibraries/env_probe.h tests/test_env_probe.c meson.build && git commit -m "feat(core): add Layer 0 host environment probe"`

---

### Task 2: Layer 1 — Unified HTTP Provider & `0600` Credentials Store (`projectLibraries/provider.h`)

**Files:**
- Create: `projectLibraries/provider.h`
- Create: `tests/test_provider.c`
- Modify: `meson.build` (register `test-provider`)

**Interfaces:**
- Consumes: `third_party/cjson/cJSON.h`, `projectLibraries/utils.h` (`agemir_credentials_path_buf`, `kv_get`, `make_parent_dirs`, `OLLAMA_ENABLED`), `<curl/curl.h>`
- Produces:
  - `typedef enum ProviderKind { PROVIDER_OLLAMA = 0, PROVIDER_GEMINI = 1, PROVIDER_OPENAI = 2, PROVIDER_ANTHROPIC = 3 } ProviderKind;`
  - `typedef struct ProviderConfig { ProviderKind kind; char base_url[256]; char model[128]; char api_key[256]; long timeout_seconds; int num_ctx; int max_output_tokens; int keep_alive_seconds; } ProviderConfig;`
  - `typedef struct ProviderRequest { const char *system_prompt; const char *user_prompt; const char *json_schema; const char *schema_name; const char *stage_label; int max_output_tokens_override; } ProviderRequest;`
  - `typedef struct ProviderResponse { int ok; char *text; long http_status; int prompt_tokens; int output_tokens; long long eval_duration_ns; int used_fallback; char error[512]; } ProviderResponse;`
  - `typedef int (*ProviderTransportFn)(const char *method, const char *url, const char *const *headers, size_t header_count, const char *body, long timeout_seconds, long *out_http_status, char **out_body, char *out_error, size_t error_size, void *ctx);`
  - `const char *provider_kind_name(ProviderKind kind);`
  - `int provider_kind_from_name(const char *name, ProviderKind *out_kind);`
  - `const char *provider_default_model(ProviderKind kind);`
  - `const char *provider_default_base_url(ProviderKind kind);`
  - `void provider_config_init(ProviderConfig *cfg, ProviderKind kind);`
  - `int provider_resolve_api_key(ProviderKind kind, char *out, size_t size);` (env var `GEMINI_API_KEY` / `OPENAI_API_KEY` / `ANTHROPIC_API_KEY` → `AGEMIR_API_KEY` → `credentials.txt`)
  - `int provider_store_api_key(ProviderKind kind, const char *key);` (atomic `.tmp` + `rename`, `0600` on POSIX via `open(..., O_WRONLY|O_CREAT|O_TRUNC, 0600)`; empty string deletes the key entry)
  - `void provider_redact_secret(char *text, const char *secret);` (replaces occurrences of `secret` when `strlen(secret) >= 4` with `[REDACTED]`)
  - `void provider_set_transport_hook(ProviderTransportFn fn, void *ctx);`
  - `int provider_complete(const ProviderConfig *cfg, const ProviderRequest *req, ProviderResponse *resp);`
  - `int provider_unload_model(const ProviderConfig *cfg);` (Ollama only: sends `/api/chat` with `keep_alive: 0`; no-op returning `1` for online providers)
  - `void provider_response_free(ProviderResponse *resp);`

- [ ] **Step 1: Write failing tests in `tests/test_provider.c`**
  Cover all exact contracts using `provider_set_transport_hook()`:
  - `test_ollama_request_and_response`: verifies URL `/api/chat` (and `OLLAMA_HOST` override without scheme), `stream: false`, `options.num_ctx`, `options.temperature`, `keep_alive: "5m"`, `format` + `think: false` when `json_schema != NULL`, extracts `message.content` + token/duration metrics, and `provider_unload_model()` sends `keep_alive: 0`.
  - `test_gemini_interactions_contract`: verifies URL `.../v1beta/interactions`, headers `x-goog-api-key` + `Api-Revision: 2026-05-20`, `system_instruction`, `input`, `generation_config.max_output_tokens`, `response_format` (`type: "text"`, `mime_type: "application/json"`, `schema`), asserts `temperature`/`top_p`/`top_k` are **absent**, extracts concatenated `steps[type=model_output].content[type=text].text`.
  - `test_openai_contract_and_json_object_fallback`: verifies URL `.../chat/completions`, `Authorization: Bearer ...`, `response_format.type == "json_schema"` with `strict: true`, and when transport returns HTTP 400 mentioning `json_schema` unsupported, retries **once** with `{"type": "json_object"}` and sets `resp.used_fallback == 1`. Also verifies empty key allowed only when custom `base_url` is set.
  - `test_anthropic_messages_contract`: verifies URL `.../v1/messages`, headers `x-api-key` + `anthropic-version: 2023-06-01`, `output_config.format` (`type: "json_schema"`, `schema`), asserts `temperature` and `output_format` are **absent**, extracts concatenated `content[type=text].text`.
  - `test_provider_http_errors_and_redaction`: HTTP 200 with `{}` / malformed JSON, HTTP 429/500 echoing the API key inside body/error — asserts `resp.ok == 0`, `strstr(resp.error, secret) == NULL`, and `[REDACTED]` appears when secret was echoed.
  - `test_credentials_store_permissions_and_precedence`: stores key via `provider_store_api_key()` to temp `AGEMIR_CREDENTIALS_FILE`, asserts POSIX mode `(st_mode & 0777) == 0600`, verifies env var overrides file, verifies empty string clears stored key.
  - `test_simulation_mode_online_fails_without_hook`: confirms behavior documented in spec §5.3.

- [ ] **Step 2: Run test to verify it fails**
  Register `test-provider` in `meson.build` and run: `meson test -C build test-provider --print-errorlogs`
  Expected: FAIL (`provider.h` not found).

- [ ] **Step 3: Implement `projectLibraries/provider.h`**
  Implement the 4 request builders/response extractors using `cJSON`, `libcurl` default transport (with `CURLOPT_TIMEOUT`, write callback growing buffer safely, `curl_slist` freed cleanly), secret redaction, `0600` credentials persistence, and simulation guards.

- [ ] **Step 4: Run verification gate**
  Run: `meson compile -C build && meson test -C build --print-errorlogs && make all test-api && git diff --check`
  Expected: All tests PASS.

- [ ] **Step 5: Commit**
  Run: `git add projectLibraries/provider.h tests/test_provider.c meson.build && git commit -m "feat(core): add Layer 1 unified HTTP provider and credentials store"`

---

### Task 3: Layer 2 — Planning JSON Schemas, Validator & Template Compiler

**Files:**
- Create: `projectLibraries/planner_schemas.h`
- Modify: `projectLibraries/project.h`
- Create: `tests/test_layered_planner.c` (Part 1: validator & compiler)
- Modify: `meson.build` (register `test-layered-planner`)

**Interfaces:**
- Consumes: `third_party/cjson/cJSON.h`, `projectLibraries/project.h` (`Project`, `Task`, `MAX_TASKS`, `is_valid_name`, `is_safe_relative_path`, `valid_ui_list`)
- Produces:
  - `#define MAX_STYLE_BYTES 8192`
  - `#define MAX_PLANNED_FILES 128`
  - Constants in `planner_schemas.h`:
    - `AGEMIR_SPEC_SCHEMA`
    - `AGEMIR_ARCHITECTURE_SCHEMA`
    - `AGEMIR_TASKS_SCHEMA`
    - `AGEMIR_EDIT_OR_FULL_SCHEMA`
    (All strictly Draft-07 subset with `additionalProperties: false` and all properties listed in `required` for OpenAI/Gemini/Anthropic/Ollama parity.)
  - Structs & functions in `project.h`:
    - `typedef struct PlannedFile { char path[256]; char responsibility[256]; } PlannedFile;`
    - `typedef struct ProjectSpec { char project_name[64]; char objective[1024]; char tech_stack[512]; char rules[1024]; int is_graphical; } ProjectSpec;`
    - `int parse_spec_json(const char *json, const char *forced_name, ProjectSpec *out, char *err, size_t err_size);`
    - `int parse_architecture_json(const char *json, PlannedFile *files, int max_files, int *out_count, char **out_style, char *err, size_t err_size);`
    - `int parse_tasks_json(const char *json, Project *project, char *err, size_t err_size);`
    - `int validate_generated_plan_collect_errors(const Project *project, char *errors, size_t errors_size);` (collects **all** errors separated by `\n`, returning `1` iff valid)
    - `char *compile_project_to_template(const Project *project);` (heap-allocated canonical template text; round-trips through `parse_template()`)

- [ ] **Step 1: Write failing tests in `tests/test_layered_planner.c`**
  - `test_schemas_are_valid_json_with_strict_fields`: parse all 4 schema strings with `cJSON_Parse()` and assert `additionalProperties: false` and every key in `properties` is present in `required`.
  - `test_validate_collects_all_errors`: construct a `Project` with multiple faults (missing `objective`, forward `READS`, bad `UI` entry, description > 300 bytes, missing final `RUN`), assert `validate_generated_plan_collect_errors()` returns `0` and reports **every** fault in `errors`.
  - `test_parse_stage_jsons_and_style_limit`: verify `parse_spec_json()` forces `project_name`, rejects objective overflow > 1023 bytes; verify `parse_architecture_json()` rejects unsafe `path` (`../x`) and `style_contract` > `MAX_STYLE_BYTES` (8192).
  - `test_compile_template_round_trips_parse_template`: compile a valid `Project` with `STYLE`, `FILE`, `READS`, `VERIFY`, `UI`, and final `RUN` to template text, write to temp file, parse back with `parse_template()`, and assert every field matches.

- [ ] **Step 2: Run test to verify it fails**
  Register `test-layered-planner` in `meson.build` and run: `meson test -C build test-layered-planner --print-errorlogs`
  Expected: FAIL (`planner_schemas.h` missing).

- [ ] **Step 3: Implement `projectLibraries/planner_schemas.h` and additions to `projectLibraries/project.h`**
  Note: keep `parse_template()` and `import_project()` fully backward compatible for hand-written templates. Update `valid_generated_plan()` limit references if shared cleanly.

- [ ] **Step 4: Run verification gate**
  Run: `meson compile -C build && meson test -C build --print-errorlogs && make all test-api && git diff --check`
  Expected: All tests PASS.

- [ ] **Step 5: Commit**
  Run: `git add projectLibraries/planner_schemas.h projectLibraries/project.h tests/test_layered_planner.c meson.build && git commit -m "feat(core): add planning JSON schemas, multi-error validator, and template compiler"`

---

### Task 4: Layer 2 — Multi-Stage Template Generator (`projectLibraries/generator.h`)

**Files:**
- Modify: `projectLibraries/generator.h`
- Modify: `tests/test_layered_planner.c` (Part 2: full multi-stage orchestration & cross-provider parity)

**Interfaces:**
- Consumes: `env_probe.h`, `provider.h`, `planner_schemas.h`, `project.h`, `agent.h` (`agent_report`, `ensure_ollama_ready`, `ensure_model`)
- Produces:
  - `int generate_project_with_provider(const ProviderConfig *provider_cfg, const char *name, const char *project_path, const char *description, int graphical);`
  - Existing `generate_project(const char *model, const char *name, const char *project_path, const char *description, int graphical)` preserved as a thin wrapper building an Ollama `ProviderConfig` (with `keep_alive_seconds = 300`, unloading once at end).
  - Emits granular `agent_report()` phases: `"preparing"`, `"planning_spec"`, `"planning_architecture"`, `"planning_tasks"`, `"validating"`, `"repairing"`, `"completed"`, `"failed"`.
  - Per-stage repair caps: Stage 1 max 2 repairs under `AGEMIR_SPEC_SCHEMA`; Stage 2 max 2 repairs under `AGEMIR_ARCHITECTURE_SCHEMA`; Stage 3 max 3 repairs under `AGEMIR_TASKS_SCHEMA`.
  - `OLLAMA_ENABLED == 0` without a transport hook bypasses LLM stages and imports `EXAMPLE_TEMPLATE_PATH` directly. With a mock transport hook installed, runs Stages 1–4 normally.

- [ ] **Step 1: Add failing orchestration tests to `tests/test_layered_planner.c`**
  - `test_planner_full_pipeline_happy_path`: mock transport serves valid Stage 1, Stage 2, Stage 3 JSON; assert generated `<name>_gen_template.txt` and `tasks.txt` exist, `config` registers project, `provider_unload_model()` called exactly **once** (not between stages), and `env_probe_format_prompt()` text appears in Stage 3 prompt.
  - `test_planner_repairs_stage1_and_stage2_with_own_schemas`: Stage 1 first reply has empty `objectives` → assert repair request passes `AGEMIR_SPEC_SCHEMA` (not `TASKS_SCHEMA`). Stage 2 first reply has unsafe `../evil.c` path → assert repair request passes `AGEMIR_ARCHITECTURE_SCHEMA`.
  - `test_planner_repairs_stage3_multiple_errors`: Stage 3 first reply has forward `READS` and missing final `RUN` → assert repair request includes **both** errors and the exact previous invalid JSON under `AGEMIR_TASKS_SCHEMA`.
  - `test_planner_cross_provider_output_parity`: run identical mock JSON stage payloads through `PROVIDER_OLLAMA` and `PROVIDER_GEMINI` configs and assert byte-identical compiled `<name>_gen_template.txt`.

- [ ] **Step 2: Run test to verify it fails**
  Run: `meson test -C build test-layered-planner --print-errorlogs`
  Expected: FAIL (`generate_project_with_provider` undefined).

- [ ] **Step 3: Implement staged `generate_project_with_provider()` in `projectLibraries/generator.h`**
  Include `env_probe.h`, `provider.h`, and `planner_schemas.h`. Guard `ensure_ollama_ready()`/`ensure_model()` so they run only when `provider_cfg->kind == PROVIDER_OLLAMA && !provider_has_transport_hook()`. Redact secrets on any logged error.

- [ ] **Step 4: Run verification gate**
  Run: `meson compile -C build && meson test -C build --print-errorlogs && make all test-api && git diff --check`
  Expected: All tests PASS.

- [ ] **Step 5: Commit**
  Run: `git add projectLibraries/generator.h tests/test_layered_planner.c && git commit -m "feat(core): implement multi-stage schema-driven template generator"`

---

### Task 5: Layer 3 — Upgraded Project Builder (`projectLibraries/agent.h`)

**Files:**
- Modify: `projectLibraries/agent.h`
- Create: `tests/test_layered_builder.c`
- Modify: `meson.build` (register `test-layered-builder`)

**Interfaces:**
- Consumes: `provider.h`, `planner_schemas.h`, `project.h`, `utils.h`
- Produces:
  - `#define LOCAL_MAX_FILE_BYTES 16384`
  - `#define ONLINE_MAX_FILE_BYTES 65536`
  - `#define EDIT_MODE_THRESHOLD_BYTES 2048`
  - `#define MAX_RETRY_HISTORY 4`
  - `void list_project_files(const char *project_path, char *out, size_t size);` (recursive, max depth 4, skips `.git`, `logs`, `.agemir_*`, `node_modules`, `__pycache__`, bounded cleanly)
  - `void scaffold_project_dirs(const char *project_path, const char *ledger_path);` (creates parent dirs for safe relative `FILE` paths before tasks run)
  - `int apply_structured_edits(const char *original, const char *json_reply, char **out_updated, int allow_full, char *err, size_t err_size);` (returns `1` on applied edit/full, `0` on parse/match failure or disallowed `mode: "full"` when `allow_full == 0`, without mutating `original`)
  - `int run_agent_with_provider(const ProviderConfig *provider_cfg, const char *project_path);`
  - Existing `run_agent(const char *project_path, const char *model)` preserved as a thin wrapper calling `run_agent_with_provider()` with an Ollama `ProviderConfig`.
  - Bug fix: `write_attempt_log()` logs `feedback` (not `""`) on failed `verify_task()`.
  - Warm retries: `keep_alive_seconds = 300` across attempts 1..`MAX_ATTEMPTS`; `provider_unload_model()` called **once** when `execute_file_task()` finishes.
  - Line-boundary truncation: `read_file_capped()` cuts at last `\n` before `max_bytes` and appends `[...truncated: N bytes omitted]\n`.

- [ ] **Step 1: Write failing tests in `tests/test_layered_builder.c`**
  - `test_scaffold_and_project_file_tree`: verifies parent dirs created for safe `FILE` paths (ignores unsafe `../escape`), verifies `list_project_files()` skips `.git`, `logs`, `.agemir_payload.txt`, and `node_modules`.
  - `test_line_boundary_truncation`: file > cap truncates at newline boundary and reports exact omitted byte count.
  - `test_warm_retries_and_single_unload`: mock transport fails `VERIFY` on attempt 1, passes on attempt 2; assert attempt 1 did NOT unload, `provider_unload_model()` was called **once** after the task loop, attempt 2 prompt contains `### PREVIOUS ATTEMPTS` with attempt 1's failure, and `logs/*.attempt1.log` records the actual verify feedback (not empty).
  - `test_edit_mode_applies_unique_patch_against_full_file`: existing file > 2 KB; attempt 2 returns `{"mode":"edits","edits":[{"find":"OLD","replace":"NEW"}],"content":""}` and succeeds preserving untouched tail.
  - `test_edit_mode_ambiguous_and_truncated_file`:
    - Duplicate `find` snippet returns `0` without altering file.
    - When input file exceeds `max_file_bytes` (`allow_full == 0`), `mode: "full"` and full-file fenced fallback are **rejected** and return edit-only retry feedback.

- [ ] **Step 2: Run test to verify it fails**
  Register `test-layered-builder` in `meson.build` and run: `meson test -C build test-layered-builder --print-errorlogs`
  Expected: FAIL (`run_agent_with_provider` undefined).

- [ ] **Step 3: Implement Layer 3 upgrades in `projectLibraries/agent.h`**
  Preserve `pause_pending()` / `PAUSE` / `SIGINT` semantics, original-file rollback on task failure, and `OLLAMA_ENABLED == 0` simulation behavior (with `run_command` / `VERIFY` tests still passing).

- [ ] **Step 4: Run verification gate**
  Run: `meson compile -C build && meson test -C build --print-errorlogs && make all test-api && git diff --check`
  Expected: All tests PASS.

- [ ] **Step 5: Commit**
  Run: `git add projectLibraries/agent.h tests/test_layered_builder.c meson.build && git commit -m "feat(core): upgrade project builder with tree context, warm retries, and safe edit mode"`

---

### Task 6: C ABI & CLI Provider Settings Integration

**Files:**
- Modify: `agemir_api.h`
- Modify: `agemir_api.c`
- Modify: `Agemir.c`
- Modify: `tests/api_smoke.c`
- Modify: `tests/api_simulation_smoke.c`

**Interfaces:**
- Consumes: `provider.h`, `generator.h` (`generate_project_with_provider`), `agent.h` (`run_agent_with_provider`)
- Produces:
  - New C API function:
    `int agemir_runtime_test_provider(AgemirRuntime *runtime, char *error, size_t error_size);`
  - Settings keys in `agemir_runtime_get_setting()` / `agemir_runtime_set_setting()`:
    - `"provider"` (`ollama`|`gemini`|`openai`|`anthropic`)
    - `"api_base_url"` (provider-scoped `<provider>_api_base_url`, rejected for `ollama`)
    - `"api_model"` (provider-scoped `<provider>_api_model`, rejected for `ollama`)
    - `"api_key"` (**write-only**: `get` always returns `0` and blanks buffer; `set` writes to `0600` credentials store)
    - `"api_key_set"` (read-only `"1"`/`"0"`)
  - Model resolution in `agemir_runtime_execute()` uses `char selected_model[128]`; when `provider != ollama`, precedence is (1) explicit non-empty, non-`"auto"` `request->model`, (2) `<provider>_api_model`, (3) `provider_default_model()`.
  - `prepare_api_execution()` skips local Ollama checks when `provider != PROVIDER_OLLAMA` and verifies an API key exists (unless OpenAI-compatible custom `base_url` is set).
  - CLI `settings_menu()` adds `4. Provider & API` (preserving `1..3` and `0`); `agemir_cli_main()` skips forced local Ollama benchmark when `provider != ollama`.

- [ ] **Step 1: Add failing API tests to `tests/api_smoke.c` and `tests/api_simulation_smoke.c`**
  - `test_api_provider_settings_isolation`: switch `provider` between `openai` (set custom URL + model + key), `gemini` (verify `api_base_url` and `api_model` are empty, `api_key_set` is `"0"`), switch back to `openai` (verify OpenAI URL/model/key preserved), verify `agemir_runtime_get_setting(rt, "api_key", buf, sizeof(buf)) == 0` and `buf[0] == '\0'`.
  - Verify `api_base_url` rejects `ftp://`, whitespace, and `ollama` provider; `api_model` rejects newlines and >= 128 bytes.
  - Verify `agemir_runtime_test_provider()` succeeds with mock transport hook and fails cleanly without hook in `OLLAMA_ENABLED=0` build when `provider == gemini`.

- [ ] **Step 2: Run tests to verify they fail**
  Run: `meson test -C build api-smoke api-simulation-smoke --print-errorlogs`
  Expected: FAIL (`agemir_runtime_test_provider` undefined).

- [ ] **Step 3: Implement updates in `agemir_api.h`, `agemir_api.c`, and `Agemir.c`**

- [ ] **Step 4: Run verification gate**
  Run: `meson compile -C build && meson test -C build --print-errorlogs && make all test-api && git diff --check`
  Expected: All tests PASS.

- [ ] **Step 5: Commit**
  Run: `git add agemir_api.h agemir_api.c Agemir.c tests/api_smoke.c tests/api_simulation_smoke.c && git commit -m "feat(api,cli): expose provider settings, key safety, and connectivity probe"`

---

### Task 7: Clean GTK4 UI Refactor + Provider Settings & Phase Feedback

**Files:**
- Modify: `ui/main_window.hpp`
- Modify: `ui/main_window.cpp`
- Modify: `ui/agemir.css`

**Interfaces:**
- Consumes: `agemir_api.h` (`agemir_runtime_get_setting`, `agemir_runtime_set_setting`, `agemir_runtime_test_provider`, `AgemirStatus.phase`)
- Produces:
  - Clean, readable multi-line C++17 `ui/main_window.cpp` preserving all 6 CLI-mapped views (`main`, `run`, `generate`, `import`, `benchmark`, `settings`).
  - Provider settings controls in Settings view: Provider `Gtk::DropDown` (`Local Ollama`, `Google Gemini`, `OpenAI / Compatible`, `Anthropic Claude`), `api_base_url` `Gtk::Entry`, `api_model` `Gtk::Entry`, `Gtk::PasswordEntry` for API key (never prefilled with secret; shows `"Key configured"` / `"No key set"` status), and `"Test connection"` button executed asynchronously on `worker_`.
  - Friendly labels in `refresh_status()` for `preparing`, `planning_spec`, `planning_architecture`, `planning_tasks`, `validating`, `repairing`, `scaffolding`, `running`, `retrying`, `completed`, `paused`, `failed`.
  - All new interactive widgets added to `unsafe_controls_` so they disable cleanly during active background work.

- [ ] **Step 1: Check if `clang-format` is available and refactor `ui/main_window.cpp` + `ui/main_window.hpp`**
  Break out the compressed 50-line layout into idiomatic methods (`build_main_page()`, `build_run_page()`, `build_generate_page()`, `build_import_page()`, `build_benchmark_page()`, `build_settings_page()`, `format_phase_label()`). Add Provider settings widgets and async `test_provider_connection()`.

- [ ] **Step 2: Add minimal matching styling in `ui/agemir.css`**
  Keep existing dark palette and `:focus-visible` outlines consistent.

- [ ] **Step 3: Compile & run headless GTK smoke (if `xvfb-run` is installed) + full test suite**
  Run: `meson compile -C build && meson test -C build --print-errorlogs && make all test-api && git diff --check`
  If `xvfb-run` is installed, run a bounded launch check: `xvfb-run -a timeout 3 ./build/agemir || true` (exit code `124` from timeout with no GTK critical/warning crash confirms window bootstrap).

- [ ] **Step 4: Commit**
  Run: `git add ui/main_window.hpp ui/main_window.cpp ui/agemir.css && git commit -m "feat(ui): refactor main window and add provider settings and planning phase labels"`

---

### Task 8: Packaging, Documentation, Live Ollama Smoke & Final Verification

**Files:**
- Modify: `packaging/README.md`
- Modify: `packaging/windows/build.sh` (add `libcurl` package note/check in comment or prerequisite message)
- Modify: `README.md` (document Meson build, `libcurl`, layered planning pipeline, and optional online API providers; note or fix broken `Documentation/terminal_access.md` reference)
- Create: `tests/live_ollama_smoke.sh` (executable; checks `curl -sf http://127.0.0.1:11434/api/tags`, skips cleanly with exit `0` when Ollama isn't running or no small model is pulled)

- [ ] **Step 1: Update `packaging/README.md`, `packaging/windows/build.sh`, and `README.md`**
  Include Fedora (`libcurl-devel`), MSYS2 UCRT64 (`mingw-w64-ucrt-x86_64-curl`), and macOS `curl` notes plus concise EN/ES sections explaining local default vs. optional API providers and env vars.

- [ ] **Step 2: Create `tests/live_ollama_smoke.sh`**
  Run `chmod +x tests/live_ollama_smoke.sh` and execute it once (`./tests/live_ollama_smoke.sh`) to verify clean skip or live pass.

- [ ] **Step 3: Run full final verification matrix**
  - Clean release Meson build + tests:
    `meson compile -C build && meson test -C build --print-errorlogs`
  - AddressSanitizer + UndefinedBehaviorSanitizer Meson build + tests (in `/tmp/agemir-asan`, deleted after):
    `meson setup /tmp/agemir-asan . -Db_sanitize=address,undefined -Dbuildtype=debug && meson compile -C /tmp/agemir-asan && meson test -C /tmp/agemir-asan --print-errorlogs && rm -rf /tmp/agemir-asan`
  - Makefile strict C build + API smokes:
    `make clean && make all test-api`
  - Static analysis (if `cppcheck` installed):
    `cppcheck --enable=warning,style,performance --error-exitcode=0 -I. -IprojectLibraries -Ithird_party/cjson Agemir.c agemir_api.c projectLibraries/*.h tests/*.c`
  - Whitespace & repo cleanliness:
    `git diff --check && git status --short`

- [ ] **Step 4: Commit**
  Run: `git add packaging/README.md packaging/windows/build.sh README.md tests/live_ollama_smoke.sh && git commit -m "docs: document layered pipeline, providers, libcurl, and add live Ollama smoke"`

---

## Self-Review Checklist (Passed)

- **Spec coverage:** Every spec section maps to a task: `agemir_resource_path()` fix (Task 0), Layer 0 `env_probe.h` (Task 1), Layer 1 `provider.h` + `0600` credentials + redaction + 4 verified REST contracts + simulation contract (Task 2), Layer 2 schemas/validator/compiler (Task 3), Layer 2 staged generator + per-stage repair + parity (Task 4), Layer 3 builder + scaffolding + tree + caps + warm retries + retry memory + log fix + truncation-safe edit mode (Task 5), Layer 4 C ABI/CLI (Task 6) and GTK4 refactor + UI (Task 7), packaging/docs/ASan/live smoke (Task 8).
- **Type & name consistency:** `ProviderKind`, `ProviderConfig`, `ProviderRequest`, `ProviderResponse`, `ProjectSpec`, `PlannedFile`, `EnvProbeInfo`, `MAX_STYLE_BYTES`, `generate_project_with_provider`, `run_agent_with_provider`, `agemir_runtime_test_provider`, and `agemir_credentials_path_buf` match identically across every task.
- **Review Focus:** All 5 high-risk failure modes are explicitly pinned to named unit tests in Tasks 0, 1, 2, 4, 5, and 6.
- **Proportion:** Concise task specs with exact signatures, invariants, assertions, and commands — zero bloated code transcripts.
