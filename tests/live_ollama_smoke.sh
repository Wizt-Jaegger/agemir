#!/usr/bin/env bash
set -euo pipefail

if ! command -v curl >/dev/null 2>&1; then
    echo "SKIP: curl is not installed"
    exit 0
fi

raw_host="${OLLAMA_HOST:-http://127.0.0.1:11434}"
raw_host="${raw_host%/}"
case "$raw_host" in
    http://*|https://*) base_url="$raw_host" ;;
    *) base_url="http://${raw_host}" ;;
esac

tmp_dir="$(mktemp -d)"
trap 'rm -rf "$tmp_dir"' EXIT

tags_file="$tmp_dir/tags.json"
if ! curl -sf --max-time 3 "${base_url}/api/tags" -o "$tags_file"; then
    echo "SKIP: Ollama is not reachable at ${base_url}"
    exit 0
fi

extract_tags() {
    if command -v python3 >/dev/null 2>&1; then
        python3 - "$1" <<'PY'
import json, sys
with open(sys.argv[1], "r", encoding="utf-8") as fh:
    data = json.load(fh)
for item in data.get("models") or []:
    name = item.get("name")
    if isinstance(name, str) and name:
        print(name)
PY
    else
        grep -oE '"name"[[:space:]]*:[[:space:]]*"[^"]+"' "$1" \
            | sed -E 's/.*"name"[[:space:]]*:[[:space:]]*"([^"]+)".*/\1/' || true
    fi
}

available_tags="$(extract_tags "$tags_file")"
chosen_model=""
for candidate in \
    "qwen:0.5b" \
    "qwen2.5-coder:0.5b" \
    "qwen2.5-coder:1.5b" \
    "qwen2.5-coder:3b" \
    "tinyllama" \
    "tinyllama:latest"; do
    if printf '%s\n' "$available_tags" | grep -Fxq "$candidate"; then
        chosen_model="$candidate"
        break
    fi
done

if [[ -z "$chosen_model" ]]; then
    echo "SKIP: no small Ollama model pulled (checked: qwen:0.5b, qwen2.5-coder:0.5b, qwen2.5-coder:1.5b, qwen2.5-coder:3b, tinyllama)"
    exit 0
fi

req_file="$tmp_dir/request.json"
resp_file="$tmp_dir/response.json"
printf '{"model":"%s","stream":false,"keep_alive":0,"options":{"num_ctx":1024,"num_predict":32,"temperature":0},"messages":[{"role":"user","content":"Reply with the single word OK."}]}\n' "$chosen_model" >"$req_file"

if ! curl -sf --max-time 30 \
    -H "Content-Type: application/json" \
    -d "@$req_file" \
    "${base_url}/api/chat" \
    -o "$resp_file"; then
    echo "FAIL: /api/chat request failed for model ${chosen_model}" >&2
    exit 1
fi

extract_content() {
    if command -v python3 >/dev/null 2>&1; then
        python3 - "$1" <<'PY'
import json, sys
with open(sys.argv[1], "r", encoding="utf-8") as fh:
    data = json.load(fh)
msg = data.get("message") or {}
content = msg.get("content")
if isinstance(content, str):
    print(content.strip())
PY
    else
        grep -oE '"content"[[:space:]]*:[[:space:]]*"[^"]*"' "$1" \
            | head -n 1 \
            | sed -E 's/.*"content"[[:space:]]*:[[:space:]]*"([^"]*)".*/\1/' || true
    fi
}

reply="$(extract_content "$resp_file")"
if [[ -z "$reply" ]]; then
    echo "FAIL: /api/chat returned empty content for model ${chosen_model}" >&2
    exit 1
fi

echo "PASS: Ollama /api/chat smoke succeeded with ${chosen_model}: ${reply}"
