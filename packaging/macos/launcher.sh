#!/bin/sh
set -eu

CONTENTS="$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)"
export AGEMIR_RESOURCE_DIR="$CONTENTS/Resources/agemir/resources"
CONFIG_DIR="${HOME:?HOME is not set}/Library/Application Support/Agemir"
export AGEMIR_CONFIG_FILE="$CONFIG_DIR/config.txt"
export AGEMIR_CREDENTIALS_FILE="$CONFIG_DIR/credentials.txt"

if [ -d "$CONTENTS/Resources/glib-2.0/schemas" ]; then
    export GSETTINGS_SCHEMA_DIR="$CONTENTS/Resources/glib-2.0/schemas"
fi
if [ -d "$CONTENTS/Resources/gtk-4.0" ]; then
    export GTK_DATA_PREFIX="$CONTENTS/Resources"
    export GTK_EXE_PREFIX="$CONTENTS"
fi
if [ -f "$CONTENTS/Resources/gdk-pixbuf-2.0/loaders.cache" ]; then
    export GDK_PIXBUF_MODULE_FILE="$CONTENTS/Resources/gdk-pixbuf-2.0/loaders.cache"
fi

exec "$CONTENTS/MacOS/agemir-bin" "$@"
