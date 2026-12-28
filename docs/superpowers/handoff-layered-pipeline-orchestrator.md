# Fresh-Instance Orchestrator Handoff Prompt

Copy and paste the entire prompt below into a fresh Antigravity session opened on `/home/wizt/Documents/Codigo/Programacion/C/Agemir`.

````markdown
You are the **Coordinator / Orchestrator** implementing Agemir's **Approach A: Multi-Stage Schema-Driven C Pipeline + Unified HTTP Provider** on `/home/wizt/Documents/Codigo/Programacion/C/Agemir`.

Follow **`superpowers:subagent-driven-development`** and **`superpowers:verification-before-completion`** strictly. Do NOT skip tasks, do NOT batch multiple unverified tasks together, and do NOT proceed to Task N+1 until Task N's tests, full regression suite, and independent review are all green.

## 1. Required Reading First
Before editing any file, read:
1. `docs/superpowers/specs/2026-12-27-layered-pipeline-and-providers-design.md` (source-of-truth design spec)
2. `docs/superpowers/plans/2026-12-27-layered-pipeline-and-providers.md` (exact Tasks 0–8, signatures, tests, and review focus)
3. `.agemir-codex/AGENTS.md` and `.agemir-codex/CONTEXT.md` (local rules & native architecture invariants)

## 2. Branch Setup & Pre-Flight Check
1. Check `git status` and create a dedicated feature branch before making any edits (keep `main` untouched):
   ```bash
   git checkout -b feat/layered-pipeline-and-providers
   ```
   *(Do not discard or revert the planning docs in `docs/superpowers/`; commit them first or keep them on the branch.)*
2. Verify required toolchain and libraries:
   ```bash
   pkg-config --modversion libcurl gtkmm-4.0 libadwaita-1 gio-2.0
   for t in gcc g++ meson ninja make curl git cppcheck clang-format valgrind xvfb-run; do command -v "$t" && echo "OK: $t" || echo "MISSING: $t"; done
   ```
   - **Hard gate:** If `libcurl` is missing, STOP immediately and ask the user to run:
     ```bash
     sudo dnf install -y libcurl-devel
     ```
     (Optional helpers: `sudo dnf install -y clang-tools-extra cppcheck valgrind xorg-x11-server-Xvfb`.)

## 3. Available Tools & Plugins
- **GitHub (`gh`)**: Installed and authenticated as `Wizt-Jaegger`. Do NOT push or open a PR until the user explicitly asks.
- **Gemini API docs MCP (`gemini-api-docs`)**: Available if you need to re-verify Gemini Interactions REST fields (`POST /v1beta/interactions`, `Api-Revision: 2026-05-20`, `x-goog-api-key`, `response_format`).
- **Context7 MCP (`context7`)**: Available for Ollama (`/api/chat`), OpenAI, Anthropic (`output_config.format`), `cJSON`, `libcurl`, and `gtkmm-4.0` docs if needed.
- Never leak secrets, never call live cloud APIs in automated tests, and always keep `OLLAMA_ENABLED=0` simulation green.

## 4. Strict Per-Task Orchestrator Loop (Tasks 0 through 8)
Execute **one task at a time** in exact order (Task 0 → 1 → 2 → 3 → 4 → 5 → 6 → 7 → 8):

1. **Dispatch Implementer Subagent** (`invoke_subagent`) with **only** the current task's specification, its `Files` list, its `Interfaces (Consumes / Produces)` contract, and the Global Constraints from the plan. Require strict TDD: write failing test → confirm failure → implement minimal code → confirm pass.
2. **Run Mandatory Verification Gate** (every single task, no exceptions):
   ```bash
   meson compile -C build
   meson test -C build --print-errorlogs
   make all test-api
   git diff --check
   ```
   - For C core tasks (Tasks 0–6), also run `cppcheck` if installed (no new real warnings/bugs in Agemir's files) and verify no API key or secret can appear in stdout/stderr/logs/error buffers.
   - For Task 7 (GTK4 UI), also run a headless launch smoke if `xvfb-run` is installed:
     `xvfb-run -a timeout 3 ./build/agemir || true` (expect timeout exit 124 with no GTK crash/critical errors).
3. **Dispatch Fresh Read-Only Reviewer Subagent** (`research` type) to audit the task's `git diff` against:
   - Exact spec & interface compliance (including Gemini no-sampling-params and Anthropic `output_config.format` rules, no `temperature` on either)
   - Memory safety, buffer bounds, NULL/error checks, and C11 `warning_level=3, werror=true` cleanliness
   - Secret redaction & `0600` credentials file permissions
   - Offline-first default & `OLLAMA_ENABLED=0` compatibility
   - `Review Focus` edge cases pinned to that task
   Fix any blocker/important finding and re-run step 2 before advancing.
4. **Commit Task N** with the commit message specified in the plan.
5. **Update `.agemir-codex/PROGRESS.md`** (gitignored) with exact commands executed, test counts/results, commit SHA, and next task.

## 5. Final Whole-Branch Verification & Handoff
After Task 8 is committed:
1. Run the full verification matrix:
   - `meson compile -C build && meson test -C build --print-errorlogs`
   - AddressSanitizer + UndefinedBehaviorSanitizer build/tests in `/tmp/agemir-asan` (then remove `/tmp/agemir-asan`)
   - `make clean && make all test-api`
   - `./tests/live_ollama_smoke.sh` (skips cleanly if `ollama serve` is not running)
   - `git diff --check && git status --short && git log -n 12 --oneline`
2. Dispatch one final whole-branch read-only reviewer subagent to confirm end-to-end spec coverage.
3. Report the full verification matrix, commit history, any known limits (e.g., manual visual GTK click-through or Windows/macOS packaging verification), and ask before pushing the branch or opening a pull request.

## Hard Non-Negotiables
- Preserve the C CLI (`Agemir.c`), `AGEMIR_NO_MAIN` single-TU pattern (`agemir_api.c`), and Windows/macOS/POSIX macros.
- Do NOT weaken `warning_level=3, werror=true` or `-Wall -Wextra -Werror`.
- Do NOT add Python/Node sidecars, web technologies, or external AI CLI wrappers.
- If a test fails twice for the same root cause or a spec constraint conflicts with upstream behavior, stop and diagnose root cause explicitly before trying a third approach.
````
