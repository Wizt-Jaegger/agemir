<div align="center">

# 🤖 Agemir

### **A**gentic **E**ngine for **M**inimal **R**esources

*Build whole software projects with a local AI model, even on low-end hardware.*
*Construye proyectos completos con un modelo de IA local, incluso en equipos modestos.*

![Language: C](https://img.shields.io/badge/language-C-blue?style=for-the-badge&logo=c)
![Powered by Ollama](https://img.shields.io/badge/powered%20by-Ollama-black?style=for-the-badge)
![Runs locally](https://img.shields.io/badge/runs-100%25%20local-success?style=for-the-badge)
![Languages](https://img.shields.io/badge/UI-EN%20%7C%20ES%20%7C%20FR%20%7C%20DE%20%7C%20JA-orange?style=for-the-badge)

**[🇬🇧 English](#-english)** · **[🇪🇸 Español](#-español)**

</div>

---

# 🇬🇧 English

## 📑 Table of contents

- [What is Agemir?](#-what-is-agemir)
- [Why Agemir?](#-why-agemir)
- [Quick start](#-quick-start)
- [Main menu](#-main-menu)
- [Two ways to create a project](#-two-ways-to-create-a-project)
- [How each task works](#-how-each-task-works)
- [Pause and resume](#-pause-and-resume)
- [Template format](#-template-format)
- [Models](#-models)
- [Providers & credentials](#-providers--credentials)
- [Graphical projects](#-graphical-projects)
- [Terminal access](#-terminal-access)
- [Project structure](#-project-structure)
- [Build](#-build)

## ✨ What is Agemir?

Agemir runs an **autonomous coding workflow** on low-end hardware. You describe a project **once**, either by filling in a template or by describing it in plain words and letting the agent write the template. Agemir then builds it **task by task** with a local [Ollama](https://ollama.com) model, **without human help**.

## 💡 Why Agemir?

Local models need a lot of RAM, and their context degrades in long chats. Agemir avoids both problems:

| Problem | Agemir's solution |
|---|---|
| 🧠 Context degrades in long chats | Every task runs in a **fresh, short-lived** model session |
| 💾 High RAM usage | The model stays warm during a task's retries (`keep_alive_seconds = 300`) and is **unloaded after each task** via `POST /api/chat` with `keep_alive: 0` (`provider_unload_model()`) |
| 📂 Lost progress | All state lives in **plain files** you can read and edit |

## 🚀 Quick start

1. **Build it** (see [Build](#-build)).
2. **Run it** and follow the first-run steps:
   1. Choose a language and enter your name.
   2. If Ollama is not installed, Agemir offers to install it, then starts the server and waits for it.
   3. A hardware benchmark runs and picks a model that fits your RAM and speed.
3. Create a project from the [main menu](#-main-menu).

> [!NOTE]
> On Linux, the Ollama installer asks for `sudo`.

### Prebuilt releases

Download native builds from [GitHub Releases](https://github.com/Wizt-Jaegger/agemir/releases):
- **Linux x86_64:** `Agemir-<version>-x86_64.AppImage` (tested with headless `xvfb-run` launch smoke on Ubuntu CI).
- **Windows x86_64:** `Agemir-<version>-windows-x86_64.zip` (portable GTK4 GUI `agemir.exe`, `agemir-cli.exe`, DLLs, resources, and `Agemir.cmd`) plus standalone `agemir-cli-<version>-windows-x86_64.exe` (built and smoke-tested natively on Windows MSYS2 UCRT64 CI).
- **macOS arm64 (`.dmg`):** `Agemir-<version>-macos-arm64.dmg` (unsigned `.app` bundle built on headless macOS CI). **Note:** the macOS `.dmg` (Apple) release was **only tested statically** (binary/plist/library relocation checks plus C-core unit tests on macOS CI); interactive macOS desktop launch and Apple Developer notarization have not yet been verified.

## 🧭 Main menu

| # | Option | Description |
|:-:|---|---|
| 1 | **Run Agent on Existing Project** | Only shown when at least one project exists |
| 2 | **Generate New Project Template** | Copies the blank template for you to fill in by hand |
| 3 | **Run Hardware Benchmark** | Re-tests your machine |
| 4 | **Import Filled Project Template** | Registers a template you filled in |
| 5 | **Generate Project From a Description** | The agent writes the template for you |
| 6 | **Settings** | Change name, language and model |
| 0 | **Exit** | |

## 🛠️ Two ways to create a project

### A) By hand ✍️

Option **2** → fill in the template → option **4** to import it.

### B) By description 💬

Option **5**. Give a **name**, a **location** and a **description** (finish with an empty line), and say whether the project is **graphical**.

1. The agent runs a **layered planning pipeline**: Layer 0 probes the environment (`env_probe.h`), Stages 1–3 generate structured JSON following JSON Schemas (`planner_schemas.h`), deterministic C validation checks and repairs each stage, and the validated spec is compiled into an Agemir template.
2. Agemir checks the compiled template with the **real parser**.
3. It is saved as `<name>_gen_template.txt` inside the project folder, then imported.

> [!TIP]
> If the agent cannot produce a valid template, Agemir tells you **which file to fix by hand**.

The project is registered in `config.txt` as `project:NAME:PATH`.

## ⚙️ How each task works

1. 📦 **A payload is built:** project context, style, project tree context (`MAX_PROJECT_TREE_BYTES` = 2000), files already built, the goal, the files in `READS`, UI templates and asset links (graphical tasks), the current file (within configurable file budgets: 16 KB local / 64 KB online), rolling retry memory (`MAX_RETRY_HISTORY_BYTES` = 1200) on retries, and the task itself.
2. 🤖 **It is sent to the active provider** (`ollama` by default, or an optional online API provider). Responses support **truncation-safe edit mode** as well as a single fenced code block written to `FILE`.
3. ✅ **`VERIFY`** (if any) runs in the project folder. On failure, the error goes back to the model for **warm retries** with rolling retry memory.
4. 🔁 **Up to 5 attempts per task.** Every attempt is logged in `<project>/logs/<file>.attemptN.log`.
5. 🛑 **A task that fails 5 times stops the whole run**, because later tasks depend on it. Its file is restored, the state is saved and you are told where the logs are. Fix the problem and run the agent again: it **resumes from that task**.
6. ⚠️ **A fatal provider/Ollama error** (for example, not enough memory) stops at once with a tip to pick a smaller model in Settings.
7. 🧹 **For local Ollama runs, the model is unloaded** once after the task's retry loop finishes (and once at the end of multi-stage project generation) via HTTP `POST /api/chat` with `keep_alive: 0` (`provider_unload_model()`), while staying warm across retries (`keep_alive_seconds = 300`).

## ⏸️ Pause and resume

- Press **Ctrl+C**, or create an **empty file called `PAUSE`** in the project folder.
- The run stops before the next task and the state is saved as `paused`.
- Run the agent again to continue from the saved task.

| File | Purpose |
|---|---|
| `progress_state.txt` | Current progress |
| `progress_log.md` | Full history |

## 📝 Template format

| Keyword | Meaning |
|---|---|
| `PROJECT_NAME` / `OBJECTIVE` / `TECH_STACK` / `RULES` | Project description (`OBJECTIVE`, `TECH_STACK` and `RULES` may be repeated) |
| `STYLE: ... END_STYLE` | Snippets or an API contract the model should follow (up to `MAX_STYLE_BYTES = 8192`) |
| `GOAL:` | Groups related tasks |
| `TASK:` | One small job |
| `FILE:` | File the task writes (relative path) |
| `RUN:` | Used **instead of** `FILE:`: a shell command, no model involved |
| `READS:` | *Optional.* Files the model must see |
| `VERIFY:` | *Optional.* Command that exits with `0` when everything is OK |
| `UI:` | *Optional.* Templates from `UI_templates_Agents` (e.g. `UI: navbar.md,login-menu.md`) |

> [!WARNING]
> On import, Agemir **rejects**: unsafe paths (`..` or absolute paths), `FILE` and `RUN` used together, and unknown `UI` files.

## 🧠 Models

`resources/models.txt` lists the models offered in Settings:

```text
tag | active params | min RAM | auto | note
```

- The menu marks each model as **[OK]** or **[X]** for your RAM and shows an **estimated speed**.
- **"Auto"** uses the benchmark result. You can also pick any model or type your own tag.
- Auto workers range from Qwen2.5 Coder 0.5B to 3B. For **Generate Project From a Description**, Auto uses the 7B planner when the machine reports at least 12 GiB of RAM and a measured benchmark of at least 10 output tokens/s. A manual model selection applies to both planning and coding.
- The generated template keeps the requested outcomes and shared interfaces in `OBJECTIVE` and `STYLE` (elephant memory). Each coding request sees one task, its direct `READS`, and its acceptance check (goldfish scope). The generated plan ends with an integration check.

### Compare two machines

Run menu option **3** on each machine with Ollama listening on the default local port and `curl` on PATH. Compare the median of three warm 128-token runs using `qwen2.5-coder:1.5b`, a 2048-token context and fixed sampling options. Save the Ollama version and `ollama ps` row, including model ID and the `PROCESSOR` column, with each result. The throughput measures output generation. Load and prompt evaluation have separate timings. Settings estimates for other model sizes are approximate.

On Windows, Agemir checks the standard per-user Ollama directory when the current session has a stale PATH. For a custom install directory, add it to PATH and launch Agemir from a fresh terminal.

> [!TIP]
> Ollama's default context window is small. If long tasks look truncated, raise it with `OLLAMA_CONTEXT_LENGTH` or `num_ctx`.

## 🔌 Providers & credentials

Agemir is **offline-first**: local `ollama` is the default provider and requires no API key. Optional online API providers are supported via `libcurl`:

| Provider | API key environment variable | Default model | Notes |
|---|---|---|---|
| `ollama` *(default)* | *(none)* | *(benchmark / Settings)* | Local server; honors `OLLAMA_HOST` |
| `gemini` | `GEMINI_API_KEY` | `gemini-4-hydrogen` | Optional online provider |
| `openai` | `OPENAI_API_KEY` | `gpt-4o-mini` | OpenAI or OpenAI-compatible endpoint |
| `anthropic` | `ANTHROPIC_API_KEY` | `claude-sonnet-4-5` | Optional online provider |

- `AGEMIR_API_KEY` can also supply a key for the active provider.
- Keys saved from the app are stored in a mode-`0600` sibling `credentials.txt` file next to `config.txt`.
- Set `AGEMIR_CREDENTIALS_FILE` to override the `credentials.txt` path (alongside `AGEMIR_RESOURCE_DIR` and `AGEMIR_CONFIG_FILE`).
- Local tasks default to a **16 KB** file budget (`LOCAL_MAX_FILE_BYTES`); online providers use a **64 KB** file budget (`ONLINE_MAX_FILE_BYTES`).

## 🎨 Graphical projects

- `resources/UI_templates_Agents` holds **design guidelines**: navbar, login menu, hamburger menu, cards grid (add your own). A task with `UI:` receives them as a guide.
- `resources/internet-sources.txt` holds **direct links to free icons and images**, one per line as `name:"url"`, and is copied into the project.

## 💻 Terminal access

Use `RUN` tasks for shell steps and **do not store sudo passwords** (there is no standalone `terminal_access.md` document in this checkout).

## 🗂️ Project structure

```text
├── Agemir.c                      CLI menu, settings, benchmark, startup checks
├── agemir_api.c / agemir_api.h   shared C core ABI for CLI and GTK4 UI
├── meson.build                   Meson build (GTK4 UI, agemir-cli, tests)
├── Makefile                      C-only Make fallback (BUILD_DIR ?= build-make)
├── projectLibraries/
│   ├── utils.h                   OS macros, input, files, config, language loader
│   ├── env_probe.h               Layer 0 environment probe
│   ├── provider.h                local/online provider layer, credentials, redaction
│   ├── planner_schemas.h         Stages 1–3 JSON Schemas, validation, repair
│   ├── models.h                  model catalog, speed estimate, RAM fit
│   ├── project.h                 template parsing, import, task ledger
│   ├── agent.h                   payload, project tree, budgets, warm retries, edit mode
│   └── generator.h               layered project template generator
├── third_party/cjson/            bundled cJSON parser/serializer
├── ui/                           GTK4/libadwaita desktop interface (gtkmm4)
├── tests/                        unit tests, API smokes, and live_ollama_smoke.sh
├── packaging/                    Linux AppImage, Windows portable, macOS DMG recipes
└── resources/
    ├── config/config.txt         generated: language, username, benchmark, model, projects
    ├── internet-sources.txt
    ├── languages/                English, French, German, Japanese, Spanish (64 lines each)
    ├── models.txt
    ├── templates/                project_template.txt, example_template.txt
    └── UI_templates_Agents/      info.txt and the UI guidelines
```

## 🔨 Build

### Prerequisites

Install `libcurl` development files for your platform (plus `gtkmm-4.0` and `libadwaita-1` when building the GTK4 UI with Meson):

- **Fedora:** `libcurl-devel`
- **MSYS2 UCRT64 (Windows):** `mingw-w64-ucrt-x86_64-curl`
- **macOS:** `curl` (`libcurl`)

### Meson (GTK4 UI + CLI + tests)

```bash
meson setup build
meson compile -C build
meson test -C build --print-errorlogs
```

### Make (C-only fallback)

Builds `agemir` CLI, `libagemir_core.a`, and API smoke tests into `BUILD_DIR` (defaults to `build-make`):

```bash
make all test-api
```

### Direct GCC (legacy single-file CLI)

**Real runs** (calls the provider):

```bash
gcc -O3 -DOLLAMA_ENABLED=1 -Ithird_party/cjson Agemir.c third_party/cjson/cJSON.c -lcurl -lm -o agemir
```

**Simulation only** (no model is called, nothing is verified; the menu shows a *SIMULATION MODE* banner):

```bash
gcc -O3 -Ithird_party/cjson Agemir.c third_party/cjson/cJSON.c -lcurl -lm -o agemir
```

<div align="right">

[⬆ Back to top](#-agemir)

</div>

---

# 🇪🇸 Español

## 📑 Tabla de contenidos

- [¿Qué es Agemir?](#-qué-es-agemir)
- [¿Por qué Agemir?](#-por-qué-agemir)
- [Inicio rápido](#-inicio-rápido)
- [Menú principal](#-menú-principal)
- [Dos formas de crear un proyecto](#-dos-formas-de-crear-un-proyecto)
- [Cómo funciona cada tarea](#-cómo-funciona-cada-tarea)
- [Pausar y reanudar](#-pausar-y-reanudar)
- [Formato de la plantilla](#-formato-de-la-plantilla)
- [Modelos](#-modelos)
- [Proveedores y credenciales](#-proveedores-y-credenciales)
- [Proyectos gráficos](#-proyectos-gráficos)
- [Acceso a la terminal](#-acceso-a-la-terminal)
- [Estructura del proyecto](#-estructura-del-proyecto)
- [Compilación](#-compilación)

## ✨ ¿Qué es Agemir?

Agemir ejecuta un **flujo de programación autónomo** en equipos de bajos recursos. Describes un proyecto **una sola vez**, ya sea llenando una plantilla o describiéndolo con tus propias palabras para que el agente escriba la plantilla. Después, Agemir lo construye **tarea por tarea** con un modelo local de [Ollama](https://ollama.com), **sin ayuda humana**.

## 💡 ¿Por qué Agemir?

Los modelos locales necesitan mucha RAM y su contexto se degrada en conversaciones largas. Agemir evita ambos problemas:

| Problema | Solución de Agemir |
|---|---|
| 🧠 El contexto se degrada en chats largos | Cada tarea se ejecuta en una **sesión nueva y de corta duración** |
| 💾 Alto uso de RAM | El modelo se mantiene caliente entre reintentos (`keep_alive_seconds = 300`) y se **descarga tras cada tarea** mediante `POST /api/chat` con `keep_alive: 0` (`provider_unload_model()`) |
| 📂 Pérdida de progreso | Todo el estado vive en **archivos de texto** que puedes leer y editar |

## 🚀 Inicio rápido

1. **Compílalo** (consulta [Compilación](#-compilación)).
2. **Ejecútalo** y sigue los pasos de la primera ejecución:
   1. Elige un idioma e ingresa tu nombre.
   2. Si Ollama no está instalado, Agemir ofrece instalarlo, luego inicia el servidor y espera a que esté listo.
   3. Se ejecuta una prueba de rendimiento del equipo y se elige un modelo adecuado para tu RAM y velocidad.
3. Crea un proyecto desde el [menú principal](#-menú-principal).

> [!NOTE]
> En Linux, el instalador de Ollama solicita `sudo`.

### Versiones precompiladas (Releases)

Descarga compilaciones nativas desde [GitHub Releases](https://github.com/Wizt-Jaegger/agemir/releases):
- **Linux x86_64:** `Agemir-<version>-x86_64.AppImage` (probado con arranque sin cabeza `xvfb-run` en CI de Ubuntu).
- **Windows x86_64:** `Agemir-<version>-windows-x86_64.zip` (paquete portátil con GUI GTK4 `agemir.exe`, `agemir-cli.exe`, DLLs, recursos y `Agemir.cmd`) más `agemir-cli-<version>-windows-x86_64.exe` (compilado y probado nativamente en CI de Windows MSYS2 UCRT64).
- **macOS arm64 (`.dmg`):** `Agemir-<version>-macos-arm64.dmg` (paquete `.app` sin firmar compilado en CI de macOS sin pantalla). **Nota:** la versión `.dmg` para macOS (Apple) **solo fue probada de forma estática** (verificación de plist, binarios, reubicación de librerías y pruebas unitarias del núcleo C en CI); el arranque gráfico interactivo en macOS y la notarización de Apple Developer aún no están verificados.

## 🧭 Menú principal

| # | Opción | Descripción |
|:-:|---|---|
| 1 | **Ejecutar el agente en un proyecto existente** | Solo aparece si existe al menos un proyecto |
| 2 | **Generar nueva plantilla de proyecto** | Copia la plantilla en blanco para llenarla a mano |
| 3 | **Ejecutar prueba de rendimiento** | Vuelve a evaluar tu equipo |
| 4 | **Importar plantilla de proyecto llena** | Registra una plantilla que ya llenaste |
| 5 | **Generar proyecto a partir de una descripción** | El agente escribe la plantilla por ti |
| 6 | **Configuración** | Cambia nombre, idioma y modelo |
| 0 | **Salir** | |

## 🛠️ Dos formas de crear un proyecto

### A) A mano ✍️

Opción **2** → llena la plantilla → opción **4** para importarla.

### B) Por descripción 💬

Opción **5**. Indica un **nombre**, una **ubicación** y una **descripción** (termina con una línea vacía), y di si el proyecto es **gráfico**.

1. El agente ejecuta un **pipeline de planificación por capas**: la Capa 0 inspecciona el entorno (`env_probe.h`), las Etapas 1–3 generan JSON estructurado según esquemas JSON (`planner_schemas.h`), la validación determinista en C comprueba y repara cada etapa y la especificación validada se compila a una plantilla de Agemir.
2. Agemir revisa la plantilla compilada con el **analizador real**.
3. Se guarda como `<nombre>_gen_template.txt` dentro de la carpeta del proyecto y luego se importa.

> [!TIP]
> Si el agente no logra producir una plantilla válida, Agemir te indica **qué archivo corregir a mano**.

El proyecto se registra en `config.txt` como `project:NOMBRE:RUTA`.

## ⚙️ Cómo funciona cada tarea

1. 📦 **Se construye un paquete de contexto:** contexto del proyecto, estilo, árbol del proyecto (`MAX_PROJECT_TREE_BYTES` = 2000), archivos ya creados, el objetivo (goal), los archivos de `READS`, plantillas de interfaz y enlaces de recursos (tareas gráficas), el archivo actual (con límites configurables: 16 KB local / 64 KB en línea), memoria rotativa de reintentos (`MAX_RETRY_HISTORY_BYTES` = 1200) y la tarea en sí.
2. 🤖 **Se envía al proveedor activo** (`ollama` por defecto o un proveedor API en línea opcional). Las respuestas admiten **modo de edición seguro ante truncamientos** además de un único bloque de código que se escribe en `FILE`.
3. ✅ **`VERIFY`** (si existe) se ejecuta en la carpeta del proyecto. Si falla, el error se devuelve al modelo en **reintentos cálidos** con memoria rotativa.
4. 🔁 **Hasta 5 intentos por tarea.** Cada intento se registra en `<proyecto>/logs/<archivo>.attemptN.log`.
5. 🛑 **Si una tarea falla 5 veces, se detiene toda la ejecución**, porque las tareas siguientes dependen de ella. Su archivo se restaura, el estado se guarda y se te indica dónde están los registros. Corrige el problema y vuelve a ejecutar el agente: **continúa desde esa tarea**.
6. ⚠️ **Un error grave del proveedor/Ollama** (por ejemplo, memoria insuficiente) detiene todo de inmediato, con la sugerencia de elegir un modelo más pequeño en Configuración.
7. 🧹 **En ejecuciones locales con Ollama, el modelo se descarga** una vez al finalizar el bucle de reintentos de cada tarea (y una vez al terminar la generación por capas) mediante HTTP `POST /api/chat` con `keep_alive: 0` (`provider_unload_model()`), manteniéndose caliente entre reintentos (`keep_alive_seconds = 300`).

## ⏸️ Pausar y reanudar

- Presiona **Ctrl+C**, o crea un **archivo vacío llamado `PAUSE`** en la carpeta del proyecto.
- La ejecución se detiene antes de la siguiente tarea y el estado se guarda como `paused`.
- Vuelve a ejecutar el agente para continuar desde la tarea guardada.

| Archivo | Propósito |
|---|---|
| `progress_state.txt` | Progreso actual |
| `progress_log.md` | Historial completo |

## 📝 Formato de la plantilla

| Palabra clave | Significado |
|---|---|
| `PROJECT_NAME` / `OBJECTIVE` / `TECH_STACK` / `RULES` | Descripción del proyecto (`OBJECTIVE`, `TECH_STACK` y `RULES` pueden repetirse) |
| `STYLE: ... END_STYLE` | Fragmentos o un contrato de API que el modelo debe seguir (hasta `MAX_STYLE_BYTES = 8192`) |
| `GOAL:` | Agrupa tareas relacionadas |
| `TASK:` | Un trabajo pequeño |
| `FILE:` | Archivo que escribe la tarea (ruta relativa) |
| `RUN:` | Se usa **en lugar de** `FILE:`: un comando de shell, sin modelo |
| `READS:` | *Opcional.* Archivos que el modelo debe ver |
| `VERIFY:` | *Opcional.* Comando que termina con `0` cuando todo está bien |
| `UI:` | *Opcional.* Plantillas de `UI_templates_Agents` (p. ej. `UI: navbar.md,login-menu.md`) |

> [!WARNING]
> Al importar, Agemir **rechaza**: rutas inseguras (`..` o rutas absolutas), `FILE` y `RUN` usados juntos, y archivos `UI` desconocidos.

## 🧠 Modelos

`resources/models.txt` enumera los modelos disponibles en Configuración:

```text
etiqueta | parámetros activos | RAM mínima | auto | nota
```

- El menú marca cada modelo como **[OK]** o **[X]** según tu RAM y muestra una **velocidad estimada**.
- **"Auto"** usa el resultado de la prueba de rendimiento. También puedes elegir cualquier modelo o escribir tu propia etiqueta.
- El modo automático usa Qwen2.5 Coder de 0.5B a 3B para programar. Al generar un proyecto desde una descripción, usa el planificador de 7B si hay al menos 12 GiB de RAM y la prueba alcanza 10 tokens de salida por segundo. La selección manual se aplica a ambas etapas.
- La plantilla conserva los resultados y contratos en `OBJECTIVE` y `STYLE`. Cada tarea incluye solo sus dependencias directas en `READS` y su verificación. El plan generado termina con una comprobación de integración.

### Comparar dos equipos

Ejecuta la opción **3** en cada equipo con Ollama en el puerto local predeterminado y `curl` en PATH. La prueba informa la mediana de tres ejecuciones de 128 tokens tras calentar `qwen2.5-coder:1.5b`, con un contexto de 2048 tokens. Guarda la versión de Ollama y la fila de `ollama ps`, incluido el ID del modelo y la columna `PROCESSOR`, junto a cada resultado. La cifra mide la generación de tokens de salida. Las velocidades de otros tamaños de modelo son estimaciones.

En Windows, Agemir busca Ollama en la carpeta estándar del usuario si la sesión aún tiene el PATH anterior. Si elegiste una carpeta de instalación personalizada, agrégala a PATH y abre Agemir desde una terminal nueva.

> [!TIP]
> La ventana de contexto predeterminada de Ollama es pequeña. Si las tareas largas se ven cortadas, auméntala con `OLLAMA_CONTEXT_LENGTH` o `num_ctx`.

## 🔌 Proveedores y credenciales

Agemir funciona **sin conexión por defecto** con `ollama` local (no requiere clave API). También admite proveedores API en línea opcionales mediante `libcurl`:

| Proveedor | Variable de entorno | Modelo por defecto | Notas |
|---|---|---|---|
| `ollama` *(por defecto)* | *(ninguna)* | *(benchmark / Configuración)* | Servidor local; respeta `OLLAMA_HOST` |
| `gemini` | `GEMINI_API_KEY` | `gemini-4-hydrogen` | Proveedor en línea opcional |
| `openai` | `OPENAI_API_KEY` | `gpt-4o-mini` | OpenAI o endpoint compatible con OpenAI |
| `anthropic` | `ANTHROPIC_API_KEY` | `claude-sonnet-4-5` | Proveedor en línea opcional |

- `AGEMIR_API_KEY` también puede suministrar la clave del proveedor activo.
- Las claves guardadas desde la aplicación se almacenan en un archivo hermano `credentials.txt` con permisos `0600` junto a `config.txt`.
- Usa `AGEMIR_CREDENTIALS_FILE` para cambiar la ruta de `credentials.txt` (junto a `AGEMIR_RESOURCE_DIR` y `AGEMIR_CONFIG_FILE`).
- Las tareas locales usan un presupuesto de **16 KB** por archivo (`LOCAL_MAX_FILE_BYTES`); los proveedores en línea usan **64 KB** (`ONLINE_MAX_FILE_BYTES`).

## 🎨 Proyectos gráficos

- `resources/UI_templates_Agents` contiene **guías de diseño**: barra de navegación, menú de inicio de sesión, menú hamburguesa y cuadrícula de tarjetas (puedes agregar las tuyas). Una tarea con `UI:` las recibe como guía.
- `resources/internet-sources.txt` contiene **enlaces directos a íconos e imágenes gratuitas**, uno por línea con el formato `nombre:"url"`, y se copia al proyecto.

## 💻 Acceso a la terminal

Usa tareas `RUN` para comandos de shell y **no guardes contraseñas de sudo** (no hay un archivo `terminal_access.md` independiente en este repositorio).

## 🗂️ Estructura del proyecto

```text
├── Agemir.c                      menú CLI, configuración, benchmark, verificaciones de inicio
├── agemir_api.c / agemir_api.h   ABI C compartida para la CLI y la interfaz GTK4
├── meson.build                   compilación con Meson (UI GTK4, agemir-cli, pruebas)
├── Makefile                      respaldo Make solo en C (BUILD_DIR ?= build-make)
├── projectLibraries/
│   ├── utils.h                   macros de SO, entrada, archivos, config, cargador de idiomas
│   ├── env_probe.h               sonda de entorno de la Capa 0
│   ├── provider.h                capa de proveedores local/en línea, credenciales, ocultación
│   ├── planner_schemas.h         esquemas JSON de las Etapas 1–3, validación, reparación
│   ├── models.h                  catálogo de modelos, estimación de velocidad, ajuste de RAM
│   ├── project.h                 análisis de plantillas, importación, registro de tareas
│   ├── agent.h                   payload, árbol, límites, reintentos cálidos, modo edición
│   └── generator.h               generador por capas de plantillas de proyecto
├── third_party/cjson/            parser/serializador cJSON incluido
├── ui/                           interfaz gráfica GTK4/libadwaita (gtkmm4)
├── tests/                        pruebas unitarias, pruebas rápidas de API y live_ollama_smoke.sh
├── packaging/                    recetas AppImage (Linux), portable (Windows) y DMG (macOS)
└── resources/
    ├── config/config.txt         generado: idioma, usuario, benchmark, modelo, proyectos
    ├── internet-sources.txt
    ├── languages/                inglés, francés, alemán, japonés, español (64 líneas c/u)
    ├── models.txt
    ├── templates/                project_template.txt, example_template.txt
    └── UI_templates_Agents/      info.txt y las guías de interfaz
```

## 🔨 Compilación

### Requisitos previos

Instala los archivos de desarrollo de `libcurl` para tu plataforma (además de `gtkmm-4.0` y `libadwaita-1` para compilar la interfaz GTK4 con Meson):

- **Fedora:** `libcurl-devel`
- **MSYS2 UCRT64 (Windows):** `mingw-w64-ucrt-x86_64-curl`
- **macOS:** `curl` (`libcurl`)

### Meson (UI GTK4 + CLI + pruebas)

```bash
meson setup build
meson compile -C build
meson test -C build --print-errorlogs
```

### Make (respaldo solo en C)

Compila la CLI `agemir`, `libagemir_core.a` y las pruebas de humo de la API en `BUILD_DIR` (por defecto `build-make`):

```bash
make all test-api
```

### GCC directo (CLI heredada de un solo archivo)

**Ejecuciones reales** (llama al proveedor):

```bash
gcc -O3 -DOLLAMA_ENABLED=1 -Ithird_party/cjson Agemir.c third_party/cjson/cJSON.c -lcurl -lm -o agemir
```

**Solo simulación** (no se llama a ningún modelo ni se verifica nada; el menú muestra un aviso de *MODO SIMULACIÓN*):

```bash
gcc -O3 -Ithird_party/cjson Agemir.c third_party/cjson/cJSON.c -lcurl -lm -o agemir
```

<div align="right">

[⬆ Volver arriba](#-agemir)

</div>
