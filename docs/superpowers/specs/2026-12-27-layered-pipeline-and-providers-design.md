# Agemir Layered Pipeline & Unified Provider Architecture — Design Spec

**Date:** 2026-12-27
**Status:** Ready for user approval (builder check resolved inline — see §6 #8–#10)
**Scope:** Multi-stage schema-driven project planning, upgraded project builder, unified local/online HTTP+JSON provider layer, C ABI + CLI + GTK4 UI integration

---

## 1. Intent & Why

Agemir (*Agentic Engine for Minimal Resources*) is an offline-first C11/C++17 native application designed to autonomously build software projects on low-RAM hardware using local Ollama models (0.5B–7B).

Two compounding bottlenecks limit project-generation quality today:

1. **One-shot template generation (`projectLibraries/generator.h`):** A single `ollama run` stdin call asks a 1.5B–7B model to simultaneously interpret a freeform user prompt, design the module architecture and shared interfaces (`STYLE`), topologically order `READS` dependencies, write OS-valid `VERIFY` shell commands, and emit a strict custom text DSL inside one fenced code block. There is no `num_ctx`, `temperature`, or JSON Schema control, the parser (`projectLibraries/project.h`) aborts on the first minor syntax error and discards the draft, retries omit the previous draft, and the planner has no awareness of installed host toolchains.
2. **Project building (`projectLibraries/agent.h`):** Every `READS` file, `context.md`, `STYLE`, and the current target file is silently clipped at `MAX_INCLUDED_BYTES` (4,000 bytes) while requiring whole-file rewrites. Workers cannot see the project file tree outside `READS`, `unload_model()` runs after *every* failed attempt (forcing full model reloads between retries), retries lack rolling history of prior attempts, and `write_attempt_log()` logs empty feedback on failed verification (`agent.h:600`).

At the same time, users who have access to online APIs (Google Gemini, OpenAI/ChatGPT or OpenAI-compatible endpoints, and Anthropic Claude) want an optional faster execution path—while keeping Agemir **offline-first by default** and keeping project structure and output quality consistent between pure local and online runs.

---

## 2. Goals, Non-Goals & Anti-Goals

### Goals
1. **Multi-stage schema-constrained template generation:** Split planning into narrow, JSON-Schema-validated stages guarded by deterministic C validators and compiled directly into Agemir's canonical template/ledger format (`<name>_gen_template.txt`, `tasks.txt`, `context.md`).
2. **Upgraded layered project builder:** Add deterministic parent-directory scaffolding, compact project file-tree visibility, larger configurable context budgets (replacing the hardcoded 4 KB cap), warm retries (unload once per task end), rolling retry memory, fixed attempt logging, and structured targeted-edit mode with automatic full-file fallback.
3. **Unified C11 HTTP+JSON provider layer:** Run local Ollama (default) and optional online providers (Google Gemini Interactions API, OpenAI / OpenAI-compatible Chat Completions API, Anthropic Messages API) through one C contract with identical structured-output schemas so local and cloud runs produce structurally consistent plans and artifacts.
4. **Offline-first preservation & full interface parity:** Preserve existing CLI menu order, `OLLAMA_ENABLED=0` simulation mode, and cross-platform macros (`Linux`, `macOS`, `Windows`). Expose provider settings and granular stage progress across `agemir_api.h`, `Agemir.c`, and the native GTK4/gtkmm4/libadwaita UI (`ui/`).
5. **100% deterministic offline testability:** Provide a transport hook so all four provider adapters, fallback paths, error handling, secret redaction, staged planning, and builder retries are verified in CI/local tests without live API keys or a running model.

### Non-Goals
- No web frontend, browser app, or Electron/WebView UI.
- No Python or Node.js sidecar/orchestrator process (violates the native single-binary constraint).
- No shelling out to external AI CLIs (`claude`, `gemini`, `codex`, `llm`).
- No telemetry, usage analytics, or cloud config/project sync.
- No token-by-token streaming rendering in V1 (non-streaming JSON responses paired with granular stage progress snapshots in `AgemirStatus` are sufficient).

### Anti-Goals
- Never write, log, echo, print, or pass API keys via process `argv`, project folders, `progress_state.txt`, attempt logs, error buffers, or `agemir_runtime_get_setting("api_key", ...)`.
- Never break offline default behavior when no API key is configured.
- Never break `OLLAMA_ENABLED=0` simulation builds or existing `api-smoke` / `api-simulation-smoke` invariants.
- Never weaken compiler strictness (`c_std=c11`, `cpp_std=c++17`, `warning_level=3`, `werror=true`).

---

## 3. Constraints

- **Languages & Standards:** C11 for core modules, `agemir_api.{h,c}`, CLI (`Agemir.c`), and tests; C++17 for GTK4/gtkmm4/libadwaita UI (`ui/`).
- **Compiler Flags:** Meson `warning_level=3`, `werror=true`; Makefile `-O3 -Wall -Wextra -Werror`.
- **Single Core Translation Unit:** `Agemir.c` remains the standalone CLI entry point; `agemir_api.c` compiles `Agemir.c` once with `#define AGEMIR_NO_MAIN` for `libagemir-core.a`. Do not link both into one binary.
- **Cross-Platform Preservation:** Keep `#if defined(_WIN32)` / `#elif defined(__APPLE__)` / POSIX branches working in `projectLibraries/`.
- **Relocatable Paths & Thread Safety:** Existing `AGEMIR_RESOURCE_DIR` and `AGEMIR_CONFIG_FILE` overrides remain supported. Fix static buffer aliasing in `agemir_resource_path()` (`projectLibraries/utils.h:66-75`) before adding more resource/credential lookups.
- **GUI Boundary:** GTK callbacks interact exclusively through `agemir_api.h` opaque handles and value snapshots—no direct internal globals or config file writes from C++.
- **Existing Dependencies:** `gtkmm-4.0 >= 4.10`, `libadwaita-1 >= 1.4`, `threads`, `gio-2.0`.
- **New Dependencies (minimal):**
  - Vendored MIT `cJSON` (`third_party/cjson/cJSON.h`, `third_party/cjson/cJSON.c`) — zero external runtime dependency.
  - `libcurl` (`dependency('libcurl')` in Meson, `-lcurl` in Makefile; Fedora: `libcurl-devel`, MSYS2 UCRT64: `mingw-w64-ucrt-x86_64-curl`, macOS: system/jhbuild `curl`).

---

## 4. Approaches Considered

| Approach | Summary | Trade-offs | Decision |
| --- | --- | --- | --- |
| **A. Multi-Stage Schema-Driven C Pipeline + Unified HTTP Provider** | Vendor `cJSON`, link `libcurl`, add Layer 0 env probe, Layer 1 unified HTTP provider (Ollama + Gemini + OpenAI-compatible + Anthropic), Layer 2 staged JSON planning + deterministic C validator/compiler, Layer 3 upgraded builder (file tree, raised caps, warm retries, retry memory, edit mode), Layer 4 API/CLI/GTK4 parity. | More upfront C refactoring and 3–4 short planning calls instead of 1 long one. Makes small local models (1.5B–3B) dramatically more reliable and ensures structural parity between local and online providers. | **Chosen** |
| **B. Lightweight Single-Pass Upgrade** | Swap `ollama run` for HTTP + one big JSON Schema for the whole template, add env probe and basic retry fixes. | Faster to ship, minimal refactoring, **but** small local models still have to solve architecture, interfaces, DAG ordering, and shell checks in one shot—leaving a wide quality gap vs. cloud models. | Rejected |
| **C. External Sidecar (Python/Node)** | Offload JSON planning and cloud SDK calls to a helper script/runtime. | Easy access to vendor SDKs, **but** breaks Agemir's native single-binary, zero-runtime-dependency architecture (`.agemir-codex/CONTEXT.md`). | Rejected |

---

## 5. Architecture & Detailed Component Contracts

### Overview

```text
  User (CLI / GTK4 UI)
          │
          ▼
   agemir_api.{h,c}  (opaque AgemirRuntime, thread-safe AgemirStatus snapshots)
          │
   ┌──────┴──────────────────────────────────────┐
   ▼                                             ▼
Layer 2: Staged Planner (generator.h)      Layer 3: Upgraded Builder (agent.h)
  Stage 0: env_probe.h (host tools)          - Pre-run parent dir scaffolding
  Stage 1: planning_spec (JSON Schema)       - Compact project file tree
  Stage 2: planning_architecture (JSON)      - Configurable context/file budgets
  Stage 3: planning_tasks (JSON Schema)      - Warm retries (unload once/task)
  Stage 4: C validator + targeted repair     - Rolling retry memory + fixed logs
  Compile -> canonical template -> import    - Edit mode w/ full-file fallback
   └──────────────────┬──────────────────────────┘
                      ▼
        Layer 1: Unified Provider (provider.h)
          ├── Ollama HTTP      (127.0.0.1:11434/api/chat, default)
          ├── Gemini REST      (/v1beta/interactions)
          ├── OpenAI-Compat    (/chat/completions + json_object fallback)
          └── Anthropic REST   (/v1/messages)
                      │
                      ▼
         libcurl + vendored cJSON  (or mock transport hook in tests)
```

### 5.1 Pre-Req: `agemir_resource_path()` Safety (`projectLibraries/utils.h`)
Replace the single shared `static char path[512]` return buffer with caller-supplied buffers (e.g., `agemir_resource_path_buf(const char *rel, char *out, size_t size)` and `agemir_config_path_buf(char *out, size_t size)`), keeping convenience macros safe by rotating a small thread-local ring buffer (`_Thread_local` on C11/POSIX/MinGW, fallback static ring if unavailable) or migrating all multi-call sites to caller-owned buffers. No function call evaluating two resource path macros in the same expression may alias.

### 5.2 Layer 0 — Host Environment Probe (`projectLibraries/env_probe.h`)
Deterministic C module (zero model calls) detecting:
- OS family string (`Linux`, `macOS`, `Windows`)
- Available CLI executables (via `PATH` lookup / `command -v` or `where.exe`, without invoking heavy tools):
  `python3`, `python`, `gcc`, `g++`, `clang`, `make`, `meson`, `ninja`, `node`, `npm`, `cargo`, `go`, `git`, `sh`, `bash`, `curl`
- Formats a compact, bounded prompt block (`env_probe_format_prompt(const EnvProbeInfo *info, char *out, size_t size)`) listing OS, detected tools, and absent tools, injected into planning Stage 3 so `VERIFY` and `RUN` commands use tools actually present on the host.
- Provides a testable lookup hook or PATH-based check so unit tests can verify detection with controlled temporary `PATH` directories.

### 5.3 Layer 1 — Unified Provider Transport (`projectLibraries/provider.h`)

#### Types
- `ProviderKind`:
  - `PROVIDER_OLLAMA = 0` (offline default)
  - `PROVIDER_GEMINI = 1`
  - `PROVIDER_OPENAI = 2` (covers OpenAI/ChatGPT and any OpenAI-compatible base URL such as OpenRouter, LM Studio, or vLLM)
  - `PROVIDER_ANTHROPIC = 3`
- `ProviderConfig`: `kind`, `base_url[256]`, `model[128]`, `api_key[256]`, `timeout_seconds` (default `180` local, `120` online), `num_ctx` (default `8192` local), `max_output_tokens` (default `4096`), `keep_alive_seconds` (Ollama: `300` for warm retries, `0` to unload; `-1` to omit).
- `ProviderRequest`: `system_prompt`, `user_prompt`, `json_schema` (nullable JSON Schema string for structured output), `schema_name` (used by OpenAI `json_schema.name`), `stage_label`, `max_output_tokens_override` (0 = use config).
- `ProviderResponse`: heap-allocated `text` (caller frees with `provider_response_free()`), `http_status`, `prompt_tokens`, `output_tokens`, `eval_duration_ns`, `used_fallback` (e.g., OpenAI `json_object` fallback), `error[512]` (always redacted), `ok`.
- `ProviderTransportFn`: callback `(const char *method, const char *url, const char *const *headers, size_t header_count, const char *body, long timeout_seconds, long *out_http_status, char **out_body, char *out_error, size_t error_size, void *ctx) -> int` installed via `provider_set_transport_hook()` for 100% offline deterministic unit tests.

#### Verified REST Contracts (exact field & header names)

1. **Ollama (local default)**
   - **URL:** `{OLLAMA_HOST or base_url or http://127.0.0.1:11434}/api/chat` (prepend `http://` if `OLLAMA_HOST` lacks a scheme; strip trailing `/`).
   - **Headers:** `Content-Type: application/json`.
   - **Body:**
     ```json
     {
       "model": "<model>",
       "messages": [
         {"role": "system", "content": "<system>"},
         {"role": "user", "content": "<user>"}
       ],
       "stream": false,
       "options": {"num_ctx": 8192, "temperature": 0.1},
       "keep_alive": "5m"
     }
     ```
     - When `json_schema != NULL`: add `"format": <parsed JSON schema object>` and `"think": false`.
     - When unloading (`keep_alive_seconds == 0`): send `"keep_alive": 0` (helper `provider_unload_model()`).
   - **Response extraction:** `message.content` (string); optional metrics `prompt_eval_count`, `eval_count`, `eval_duration`.

2. **Google Gemini (Interactions API)**
   - **URL:** `{base_url or https://generativelanguage.googleapis.com}/v1beta/interactions`
   - **Headers:**
     - `x-goog-api-key: <api_key>`
     - `Content-Type: application/json`
     - `Api-Revision: 2026-05-20`
   - **Body:**
     ```json
     {
       "model": "<model>",
       "system_instruction": "<system>",
       "input": "<user>",
       "generation_config": {"max_output_tokens": 4096}
     }
     ```
     - When `json_schema != NULL`: add `"response_format": {"type": "text", "mime_type": "application/json", "schema": <parsed JSON schema object>}`.
     - **Explicit prohibition:** Do **NOT** send `temperature`, `top_p`, or `top_k` (deprecated on Gemini 3.6+/4).
   - **Response extraction:** Iterate `steps[]`, find objects with `type == "model_output"`, concatenate `content[]` entries where `type == "text"` reading their `text` string.

3. **OpenAI / OpenAI-Compatible**
   - **URL:** `{base_url or https://api.openai.com/v1}/chat/completions` (strip trailing `/`).
   - **Headers:**
     - `Authorization: Bearer <api_key>` (omit header only if key is empty and user explicitly targets a local OpenAI-compatible server via custom `base_url`)
     - `Content-Type: application/json`
   - **Body:**
     ```json
     {
       "model": "<model>",
       "messages": [
         {"role": "system", "content": "<system>"},
         {"role": "user", "content": "<user>"}
       ],
       "max_tokens": 4096
     }
     ```
     - When `json_schema != NULL`: add `"response_format": {"type": "json_schema", "json_schema": {"name": "<schema_name>", "strict": true, "schema": <parsed JSON schema object>}}`.
     - **Compatibility fallback:** If the server returns HTTP 400 and the response body mentions `json_schema` / `response_format` being unsupported, retry **once** replacing `response_format` with `{"type": "json_object"}` and mark `used_fallback = 1`.
   - **Response extraction:** `choices[0].message.content` (string).

4. **Anthropic Messages API**
   - **URL:** `{base_url or https://api.anthropic.com}/v1/messages`
   - **Headers:**
     - `x-api-key: <api_key>`
     - `anthropic-version: 2023-06-01`
     - `Content-Type: application/json`
   - **Body:**
     ```json
     {
       "model": "<model>",
       "max_tokens": 4096,
       "system": "<system>",
       "messages": [{"role": "user", "content": "<user>"}]
     }
     ```
     - When `json_schema != NULL`: add `"output_config": {"format": {"type": "json_schema", "schema": <parsed JSON schema object>}}`.
     - **Explicit prohibition:** Do **NOT** send `temperature` or deprecated `output_format`.
   - **Response extraction:** Concatenate `content[]` blocks where `type == "text"` reading their `text` string.

#### Default Online Model Suggestions
Users may enter any model tag. Built-in defaults when `api_model` is empty:
- Gemini: `gemini-4-hydrogen` (overrideable in Settings)
- OpenAI: `gpt-4o-mini` (overrideable; supports any OpenAI-compatible model tag)
- Anthropic: `claude-sonnet-4-5` (overrideable in Settings)

#### Credentials & Secret Redaction
- **Resolution order for API key:**
  1. Provider-specific environment variable: `GEMINI_API_KEY`, `OPENAI_API_KEY`, `ANTHROPIC_API_KEY`
  2. Generic override env var: `AGEMIR_API_KEY`
  3. Dedicated credentials file: `AGEMIR_CREDENTIALS_FILE` env var if set, otherwise sibling `credentials.txt` next to `config.txt` (same `key:value` format using keys `gemini_api_key`, `openai_api_key`, `anthropic_api_key`).
- **File permissions:** On POSIX, write credentials atomically (`.tmp` + `rename`) with `chmod(path, 0600)` (via `open(..., O_WRONLY | O_CREAT | O_TRUNC, 0600)` or `fchmod`). On Windows, document per-user `%APPDATA%\Agemir\credentials.txt`.
- **Redaction:** `provider_redact_secret(char *buf, const char *secret)` replaces any occurrence of a non-empty secret (length >= 4) with `[REDACTED]` in all error strings, HTTP diagnostics, and attempt logs.
- **Settings API:** `api_key` is write-only in `agemir_runtime_set_setting()`; `agemir_runtime_get_setting("api_key", ...)` always returns `0` (failure) and blanks the buffer. `agemir_runtime_get_setting("api_key_set", ...)` returns `"1"` if a key resolves (env or file) for the active provider, else `"0"`.

#### Simulation Mode (`OLLAMA_ENABLED == 0`)
When compiled with `-DOLLAMA_ENABLED=0`, provider execution never hits the network unless a test explicitly installs a mock transport hook:
- **`provider_complete()` without a transport hook:**
  - If `json_schema == NULL` and `provider == PROVIDER_OLLAMA`, returns canned simulated fenced text (matching legacy behavior).
  - If `provider != PROVIDER_OLLAMA` (online providers) or `agemir_runtime_test_provider()` is called without a hook, fails cleanly with `ok = 0` and `"Online provider disabled in simulation build (compile with -DOLLAMA_ENABLED=1)."` — tests install the mock transport hook to exercise online paths.
- **`generate_project()` without a transport hook:** Bypasses the LLM stages and imports `EXAMPLE_TEMPLATE_PATH` directly through `parse_template()` + `import_project()` (preserving legacy simulation behavior without needing fragile canned JSON fixtures). When a mock transport hook *is* installed, all Stages 1–4 execute normally in `OLLAMA_ENABLED=0` builds too.

### 5.4 Layer 2 — Multi-Stage Schema-Driven Template Planner (`projectLibraries/planner_schemas.h`, `projectLibraries/project.h`, `projectLibraries/generator.h`)

#### Schemas (`planner_schemas.h`)
All schemas use JSON Schema Draft-07 subset compatible with Ollama, Gemini Interactions, OpenAI strict mode (`additionalProperties: false`, every property in `required`), and Anthropic `output_config.format`:

1. **`SPEC_SCHEMA` (Stage 1 — `planning_spec`):**
   ```json
   {
     "project_name": "string",
     "objectives": ["R1 ..."],
     "tech_stack": ["..."],
     "rules": ["..."],
     "is_graphical": false
   }
   ```
2. **`ARCHITECTURE_SCHEMA` (Stage 2 — `planning_architecture`):**
   ```json
   {
     "files": [{"path": "relative/path", "responsibility": "..."}],
     "style_contract": "compact shared API contract, entry point, data shapes"
   }
   ```
3. **`TASKS_SCHEMA` (Stage 3 — `planning_tasks`):**
   ```json
   {
     "goals": [
       {
         "name": "Goal title",
         "tasks": [
           {
             "description": "R1 ... (1-300 chars)",
             "kind": "file | run",
             "file": "relative/path or empty for run",
             "reads": ["earlier/file"],
             "verify": "shell check or empty",
             "run": "shell command for kind=run or empty",
             "ui": ["navbar.md"]
           }
         ]
       }
     ]
   }
   ```

#### Stage Flow & Deterministic Repair Loop
- **Stage 0 (`preparing`):** Run `env_probe_collect()` to capture host OS and installed tools.
- **Stage 1 (`planning_spec`):** Pass user description, forced project name, and graphical flag. Normalize output into `ProjectSpec`; force `project_name` to user's validated name. Validate `SPEC_SCHEMA` invariants immediately (`objectives` non-empty, `tech_stack` non-empty, total joined `objectives` <= `1023` bytes, `tech_stack` <= `511` bytes, `rules` <= `1023` bytes — matching `Project` struct buffers in `project.h`). If Stage 1 fails validation, repair **Stage 1** directly using `SPEC_SCHEMA` (up to 2 repair attempts).
- **Stage 2 (`planning_architecture`):** Pass normalized spec + available UI template names (if graphical). Produce planned files list + `style_contract`. Validate `ARCHITECTURE_SCHEMA` invariants immediately (`files` non-empty, all `path` entries pass `is_safe_relative_path()`, `style_contract` non-empty and <= `MAX_STYLE_BYTES = 8192` bytes, keeping `style_contract` compact for small local models while doubling the legacy 4,000-byte limit). If Stage 2 fails validation, repair **Stage 2** directly using `ARCHITECTURE_SCHEMA` (up to 2 repair attempts).
- **Stage 3 (`planning_tasks`):** Pass spec + architecture + `env_probe_format_prompt()` + available UI templates. Produce ordered goals and tasks.
- **Stage 4 (`validating` / `repairing`):** Deterministic C validator (`validate_generated_plan_collect_errors()`) gathers **all** task/plan errors into a single multi-line buffer instead of stopping at the first error:
  - Task missing `goal` or `description`, or `description` > 300 bytes
  - Invalid `kind` (must be `"file"` or `"run"`)
  - `kind == "file"` with unsafe/empty `file` path or non-empty `run`
  - `kind == "run"` with empty `run` or non-empty `file`/`verify`
  - `reads` entries that are unsafe or do not match a `file` output of an earlier task
  - `ui` entries that do not exist in `UI_TEMPLATES_DIR`
  - Missing final integration `RUN` task
  - `objectives`/`tech_stack`/`rules`/`style_contract` bounds re-checked against `Project` capacities (safety net for callers passing pre-built JSON directly to the validator)
  - If Stage 3 task errors exist: run up to **3** targeted repair calls (passing the exact invalid Stage 3 JSON + full error list under `TASKS_SCHEMA`). If a direct-JSON caller hits Stage 1/2 field errors, report them clearly without trying to repair them with `TASKS_SCHEMA`.
- **Compile & Import:** Deterministically serialize the validated `Project` struct into canonical Agemir template syntax (`compile_project_to_template()`), write `<name>_gen_template.txt`, run existing `parse_template()` + `validate_generated_plan()` sanity check, then call `import_project()`. Custom DSL syntax failures are eliminated entirely.
- **Resource Lifecycle:** For local Ollama, keep the planner model warm across Stages 1–4 and call `provider_unload_model()` once when `generate_project()` returns (success or failure).
- **Backward Compatibility:** Keep `parse_template()` and hand-written template import (`AGEMIR_IMPORT_TEMPLATE`) working identically.

### 5.5 Layer 3 — Upgraded Project Builder (`projectLibraries/agent.h`)

1. **Pre-run deterministic scaffolding:** Before the first worker task, scan pending `FILE` tasks in `tasks.txt` and create parent directories safely (only for paths passing `is_safe_relative_path()`).
2. **Project file tree:** Add `list_project_files()` (recursive, depth-limited, skipping `.git`, `logs`, `.agemir_*`, `node_modules`, `__pycache__`, bounded to ~2,000 bytes) and include a `### PROJECT FILES ###` block in every worker prompt alongside `context.md`, `STYLE`, and direct `READS`.
3. **Configurable context & file caps (replacing hardcoded 4,000-byte clip):**
   - Local provider defaults: `num_ctx = 8192`, `max_file_bytes = 16384`.
   - Online provider defaults: `max_file_bytes = 65536`.
   - Truncation (`read_file_capped()`) cuts cleanly at the last `\n` before the cap and appends a clear `[...truncated: N bytes omitted]` marker.
4. **Warm retries & single unload:** During `execute_file_task()`, send `keep_alive_seconds = 300` on attempts 1..`MAX_ATTEMPTS`. Call `provider_unload_model()` **once** after the retry loop exits (whether `TASK_DONE`, `TASK_FAILED`, `TASK_PAUSED`, or `TASK_ERROR`).
5. **Rolling retry memory + fixed attempt log:**
   - Track a bounded summary (`MAX_RETRY_HISTORY = 4`, ~1,200 bytes total) of previous attempts in the current task (attempt number, reason/extraction failure, tail of `VERIFY` output) and include it under `### PREVIOUS ATTEMPTS (avoid repeating these mistakes) ###`.
   - Fix the existing bug at `agent.h:600` where `write_attempt_log()` passed `""` instead of `feedback` when `verify_task()` failed.
6. **Structured targeted-edit mode with full-file fallback:**
   - On retry attempts (`attempt >= 2`) when editing an existing file larger than `EDIT_MODE_THRESHOLD_BYTES` (2,048 bytes), send `EDIT_OR_FULL_SCHEMA`:
     ```json
     {
       "mode": "edits | full",
       "edits": [{"find": "exact snippet", "replace": "replacement"}],
       "content": "complete file content when mode == full"
     }
     ```
   - `apply_structured_edits()` applies each `find`/`replace` sequentially against the **full on-disk file buffer** only if every `find` occurs **uniquely** (exact match count == 1).
   - **Truncation safety invariant:** When the current target file exceeds `max_file_bytes` (so the prompt showed a `[...truncated: N bytes omitted]` copy), `execute_file_task()` **rejects** `mode == "full"` and disables full-file fenced-block fallback to prevent silently deleting the omitted tail of the file. Instead, it retries with edit-only feedback (`"Input file was truncated; return unique find/replace edits only"`). Full-file fallback applies only when the entire target file fit untruncated in the prompt.

### 5.6 Layer 4 — C ABI, CLI & GTK4 UI

#### C ABI (`agemir_api.h`, `agemir_api.c`)
- Keep all existing structs and functions intact (source/binary compatible within the repo).
- Extend `agemir_runtime_get_setting()` keys (read-only additions):
  - `"provider"` → `"ollama"` | `"gemini"` | `"openai"` | `"anthropic"` (default `"ollama"`)
  - `"api_base_url"` → configured base URL for the **active provider** (stored in `config.txt` as `api_base_url` for `openai`, ignored for `ollama`, and provider-scoped as `<provider>_api_base_url` for online providers so switching providers never leaks an OpenRouter URL into Gemini/Anthropic)
  - `"api_model"` → configured model tag for the **active provider** (stored as `<provider>_api_model` for online providers; returns `""` when unset so the UI shows the provider's default placeholder)
  - `"api_key_set"` → `"1"` if a key resolves for the active provider, else `"0"`
  - `"api_key"` → **always returns `0` and sets output buffer to `""`** (write-only security invariant)
- Extend `agemir_runtime_set_setting()` keys:
  - `"provider"` → validates one of `"ollama"`, `"gemini"`, `"openai"`, `"anthropic"`
  - `"api_base_url"` → validates empty or `http://` / `https://` prefix, no whitespace/newlines, `< 256` bytes; writes `<provider>_api_base_url` for the active online provider (rejected for `ollama` with `0`)
  - `"api_model"` → validates no newlines, `< 128` bytes; writes `<provider>_api_model` for the active online provider (empty resets to provider default; rejected for `ollama` with `0`)
  - `"api_key"` → writes to the `0600` credentials file for the currently active provider (rejects newlines, `< 256` bytes; empty clears the stored key for the active provider)
- **Model resolution precedence in `agemir_runtime_execute()`:**
  - Raise the local `selected_model` buffer from `64` to `128` bytes (matching `ProviderConfig.model[128]`).
  - When `provider == PROVIDER_OLLAMA`: preserve existing behavior (empty/`"auto"` resolves via catalog, with the 12 GiB RAM / 10 tps `qwen2.5-coder:7b` override for `AGEMIR_GENERATE_PROJECT`).
  - When `provider != PROVIDER_OLLAMA`: skip Ollama catalog auto-selection entirely. Precedence is: (1) explicit non-empty, non-`"auto"` `request->model`, (2) `<provider>_api_model` from config, (3) built-in default for that provider (`gemini-4-hydrogen`, `gpt-4o-mini`, `claude-sonnet-4-5`).
- Add connectivity probe function:
  ```c
  int agemir_runtime_test_provider(AgemirRuntime *runtime,
                                   char *error, size_t error_size);
  ```
  Sends a minimal ping prompt (`"Reply with OK"`, `max_output_tokens = 16`, `timeout = 30s`) through `provider_complete()` and returns `1` on success (or `0` with redacted diagnostic in `error`).
- Add `provider_kind` / `active_model` visibility inside `AgemirStatus` (append new fields `char stage[32];` — or reuse `phase[32]` cleanly with documented values: `preparing`, `planning_spec`, `planning_architecture`, `planning_tasks`, `validating`, `repairing`, `scaffolding`, `running`, `retrying`, `completed`, `paused`, `failed`). Reusing `phase[32]` keeps `AgemirStatus` compact and backward-compatible with existing polling code.
- Ensure `prepare_api_execution()` only requires local Ollama installation/server startup when `provider == PROVIDER_OLLAMA`. When an online provider is selected, verify an API key is available (unless custom OpenAI-compatible `base_url`) instead of failing because Ollama isn't installed.

#### CLI (`Agemir.c`)
- Preserve main menu order (`1..6`, `0`).
- Under `6. Settings`, keep options `1` (Name), `2` (Language), `3` (Model), `0` (Back), and add:
  - `4. Provider & API` — choose provider (`ollama` / `gemini` / `openai` / `anthropic`), optional base URL (shown for `openai`/custom), model tag, API key entry (stored via `0600` credentials helper; never echoed back), and option to test the connection.
- When `provider != ollama`, `agemir_cli_main()` skips the forced local Ollama benchmark on first run.

#### GTK4 UI (`ui/main_window.hpp`, `ui/main_window.cpp`, `ui/agemir.css`)
- Reformat `ui/main_window.cpp` from its compressed 50-line layout into idiomatic, readable multi-line C++17 matching repository conventions (no behavioral regressions on existing CLI-mapped views).
- In Settings view, add a Provider section:
  - `Gtk::DropDown` for Provider (`Local Ollama`, `Google Gemini`, `OpenAI / Compatible`, `Anthropic Claude`)
  - `Gtk::Entry` for API base URL (editable/visible when relevant)
  - `Gtk::Entry` for API model tag (with default placeholder per provider)
  - `Gtk::PasswordEntry` for API key + status label (`"Key configured"` / `"No key set"`; never prefilled with secret text)
  - `Gtk::Button` for `"Test connection"` running asynchronously on `worker_` via `agemir_runtime_test_provider()`
- Surface new planning/building phase strings (`planning_spec`, `planning_architecture`, `planning_tasks`, `validating`, `repairing`, `scaffolding`, `running`, `retrying`, `completed`, `paused`, `failed`) as friendly human-readable labels in the existing feedback strip outside the view stack.

---

## 6. Calls Made by Design Author (Reviewable Defaults)

1. **`libcurl` over shelling out to `curl`:** Chosen for clean TLS, reliable timeouts, safe header handling without spawning shells, and zero chance of API keys leaking into process lists (`ps`).
2. **Vendored `cJSON` (`third_party/cjson/`) over system JSON packages:** Avoids platform package variance across Fedora, MSYS2, and macOS while adding only two tiny MIT-licensed files.
3. **Gemini Interactions API (`POST /v1beta/interactions`) with `Api-Revision: 2026-05-20`:** Verified current upstream Gemini REST API contract supporting `response_format` JSON Schema and `x-goog-api-key` header; omits deprecated `temperature`/`top_p`/`top_k`.
4. **Anthropic `output_config.format` (not deprecated `output_format` or `temperature`):** Verified against current Anthropic Messages API docs.
5. **Plain-text `0600` sibling `credentials.txt` (env vars take precedence):** Cross-platform without introducing `libsecret` / Keychain / WinCred native platform deps in V1.
6. **Reusing `AgemirStatus.phase` for granular planning/building phases:** Avoids redundant struct fields and keeps existing GTK/CLI polling logic unified.
7. **Deferring full 5-language UI localization of GTK widgets:** Kept out of scope for this milestone so the diff stays focused on layered generation, providers, and clean UI refactoring.
8. **Per-stage validation/repair with `MAX_STYLE_BYTES = 8192`:** Repairing Stages 1 and 2 with their own schemas (`SPEC_SCHEMA`, `ARCHITECTURE_SCHEMA`, up to 2 attempts each) before Stage 3 avoids trying to fix missing spec/style fields through `TASKS_SCHEMA`.
9. **Provider-scoped `<provider>_api_model` / `<provider>_api_base_url` keys & `request->model` precedence:** Switching between Gemini/OpenAI/Anthropic preserves each provider's settings cleanly; explicit non-`"auto"` `request->model` overrides `api_model`, and `selected_model` expands to 128 bytes.
10. **Truncation-safe edit mode & clear `OLLAMA_ENABLED=0` contract:** Disallow `mode: "full"` and full-file fallback whenever an existing file exceeded `max_file_bytes` (so the tail is never silently deleted); in simulation builds without a mock transport hook, online calls fail cleanly and `generate_project()` imports `EXAMPLE_TEMPLATE_PATH` directly.

---

## 7. What Is Left to the Builder

- Internal static helper naming and decomposition within each header file.
- Exact CSS spacing/borders for the new Provider settings controls in `ui/agemir.css`.
- Exact phrasing of non-test-pinned human-readable error messages (as long as they remain concise, actionable, and secret-redacted).
- Optional helper script details inside `tests/live_ollama_smoke.sh` (must skip gracefully when Ollama is not running or no model is pulled).
