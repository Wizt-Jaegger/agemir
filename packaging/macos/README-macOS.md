# Agemir on macOS / Agemir en macOS

> **Static-only testing notice / Nota sobre pruebas en macOS:**
> This macOS release archive (`Agemir-<version>-macos-source.tar.gz`) is shipped
> without a prebuilt `.dmg`. The macOS code paths (`#if defined(__APPLE__)`,
> POSIX `termios`/`0600` credentials, and `-Wstrict-prototypes` Clang fixes) were
> **only tested statically** — no interactive macOS desktop `.app`/`.dmg` launch
> or Apple Developer notarization has been verified yet.
>
> Este paquete para macOS se distribuye sin un `.dmg` precompilado. Las rutas de
> código para macOS fueron **probadas únicamente de forma estática**; todavía no
> se ha verificado el arranque gráfico interactivo ni la notarización de Apple
> Developer.

---

## English

### Prerequisites

1. Xcode Command Line Tools (Clang + `libcurl` + `make`):
   ```bash
   xcode-select --install
   ```
2. Optional — for the **GTK4 desktop UI**:
   ```bash
   brew install meson ninja pkg-config gtkmm4 libadwaita
   ```
3. Optional — for offline local models: install [Ollama](https://ollama.com/download) and pull a model (for example `ollama pull qwen2.5-coder:1.5b`). You can also use online providers (`gemini`, `openai` / OpenAI-compatible, `anthropic`) without Ollama.

### Option A — Quick CLI Build (no Homebrew needed)

From the extracted folder:

```bash
make all
./build-make/agemir
```

### Option B — Full GTK4 Desktop UI + CLI (with Homebrew)

From the extracted folder:

```bash
meson setup build-macos . --buildtype=release
meson compile -C build-macos
meson test -C build-macos --print-errorlogs
./build-macos/agemir      # GTK4 UI
./build-macos/agemir-cli  # Terminal CLI
```

### Credentials & Configuration

By default Agemir reads `resources/config/config.txt`. To store config and API
keys in the standard macOS user directory:

```bash
export AGEMIR_CONFIG_FILE="$HOME/Library/Application Support/Agemir/config.txt"
export AGEMIR_CREDENTIALS_FILE="$HOME/Library/Application Support/Agemir/credentials.txt"
```

You can also pass API keys via `GEMINI_API_KEY`, `OPENAI_API_KEY`,
`ANTHROPIC_API_KEY`, or `AGEMIR_API_KEY`. Saved keys are written with mode
`0600`.

### Optional `.app` / `.dmg` Bundle

If you have GTK-OSX `jhbuild` + `gtk-mac-bundler` + `create-dmg`, a provisional
recipe is included under `packaging/macos/build.sh`.

---

## Español

### Requisitos previos

1. Xcode Command Line Tools (Clang + `libcurl` + `make`):
   ```bash
   xcode-select --install
   ```
2. Opcional — para la **interfaz gráfica GTK4**:
   ```bash
   brew install meson ninja pkg-config gtkmm4 libadwaita
   ```
3. Opcional — para modelos locales offline: instala [Ollama](https://ollama.com/download) y descarga un modelo (por ejemplo `ollama pull qwen2.5-coder:1.5b`). También puedes usar proveedores en línea (`gemini`, `openai` / compatible, `anthropic`) sin Ollama.

### Opción A — Compilación rápida del CLI (sin Homebrew)

Desde la carpeta descomprimida:

```bash
make all
./build-make/agemir
```

### Opción B — Interfaz gráfica GTK4 + CLI (con Homebrew)

Desde la carpeta descomprimida:

```bash
meson setup build-macos . --buildtype=release
meson compile -C build-macos
meson test -C build-macos --print-errorlogs
./build-macos/agemir      # Interfaz GTK4
./build-macos/agemir-cli  # CLI en terminal
```

### Credenciales y configuración

Por defecto Agemir usa `resources/config/config.txt`. Para guardar la
configuración y claves en el directorio de usuario de macOS:

```bash
export AGEMIR_CONFIG_FILE="$HOME/Library/Application Support/Agemir/config.txt"
export AGEMIR_CREDENTIALS_FILE="$HOME/Library/Application Support/Agemir/credentials.txt"
```

También puedes usar las variables `GEMINI_API_KEY`, `OPENAI_API_KEY`,
`ANTHROPIC_API_KEY` o `AGEMIR_API_KEY`. Las claves guardadas se almacenan con
permisos `0600`.

### Paquete `.app` / `.dmg` opcional

Si dispones de GTK-OSX `jhbuild` + `gtk-mac-bundler` + `create-dmg`, se incluye
una receta provisional en `packaging/macos/build.sh`.
