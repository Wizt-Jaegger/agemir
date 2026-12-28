# Native package recipes

Packaging is intentionally gated on a successful Linux GTK window smoke. That
gate is stable locally, but the output formats have different verification
status:

| Platform | Recipe | Status |
| --- | --- | --- |
| Linux x86_64 | `linux/appimage/build.sh` | Automated in `.github/workflows/release.yml` (`ubuntu-24.04`) with `meson test` and headless `xvfb-run` AppImage launch smoke. |
| Windows x86_64 | `windows/build.sh` | Automated in `.github/workflows/release.yml` (`windows-latest` MSYS2 UCRT64) with native `windows-smoke` test, DLL check, and `agemir-cli.exe` EOF smoke. Produces a portable `.zip` (`agemir.exe` + `agemir-cli.exe` + DLLs + GTK data + `Agemir.cmd`) and standalone `agemir-cli-*.exe`. |
| macOS | `macos/README-macOS.md` (`macos/build.sh` optional) | Automated in `.github/workflows/release.yml` as `Agemir-<version>-macos-source.tar.gz` containing `README-macOS.md` and build sources (no prebuilt `.dmg` in release). **macOS paths are only tested statically** — no interactive macOS GUI click-through or Apple Developer notarization yet. |

All package launchers point the C core at bundled read-only resources and put
mutable config and credentials in the user's config directory. Direct CLI and
development launches retain the historical relative `resources/` paths unless
the `AGEMIR_RESOURCE_DIR`, `AGEMIR_CONFIG_FILE`, or `AGEMIR_CREDENTIALS_FILE`
environment variables are set.

Agemir is offline-first and defaults to a local Ollama runtime. Optional online
API providers (`gemini`, `openai` / OpenAI-compatible, `anthropic`) are also
supported via `libcurl` and read API keys from environment variables or a
mode-`0600` sibling `credentials.txt` file (override with
`AGEMIR_CREDENTIALS_FILE`).

## Linux AppImage

Run `packaging/linux/appimage/build.sh` on Linux after installing Meson, Ninja,
the `libcurl` development headers (`libcurl-devel` on Fedora), linuxdeploy, the
linuxdeploy GTK plugin, and AppImage tooling expected by linuxdeploy. It
compiles and tests the Meson build, stages an AppDir, deploys GTK4 resources
(`DEPLOY_GTK_VERSION=4`), and emits `dist/Agemir-<version>-x86_64.AppImage`.
The GTK plugin currently selects its X11 backend in the AppImage hook.

## Windows portable executable

Run `packaging/windows/build.sh` from the MSYS2 UCRT64 shell. Required packages
are `mingw-w64-ucrt-x86_64-gcc`, `mingw-w64-ucrt-x86_64-meson`,
`mingw-w64-ucrt-x86_64-ninja`, `mingw-w64-ucrt-x86_64-pkgconf`,
`mingw-w64-ucrt-x86_64-gtk4`, `mingw-w64-ucrt-x86_64-gtkmm-4.0`,
`mingw-w64-ucrt-x86_64-libadwaita`, and `mingw-w64-ucrt-x86_64-curl`. The recipe
compiles and stages the executable and its runtime files. It does not install
Ollama.

Run `Agemir.cmd` from the output folder to set resource, config, and
credentials paths (`AGEMIR_CREDENTIALS_FILE=%APPDATA%\Agemir\credentials.txt`)
before starting `agemir.exe`. The executable is included directly for
integrations that set those environment variables themselves.

## macOS package (source archive + README)

GitHub Releases ship `Agemir-<version>-macos-source.tar.gz` containing
`README-macOS.md` with step-by-step instructions to build the CLI (`make all`
with Apple Clang + `libcurl`) or the GTK4 UI (`meson` + Homebrew `gtkmm4` /
`libadwaita`). A provisional `packaging/macos/build.sh` recipe for GTK-OSX
`jhbuild` + `gtk-mac-bundler` + `create-dmg` remains included if you want to
build an `.app` / `.dmg` locally.

Releases are built and published by `.github/workflows/release.yml` when a `v*`
tag is pushed (or via manual `workflow_dispatch`). macOS code paths are only
tested statically; no prebuilt `.dmg` is published in releases.
