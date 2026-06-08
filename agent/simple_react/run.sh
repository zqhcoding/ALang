#!/bin/bash
# Simple ReAct Agent launcher
# Usage: ./agent/simple_react/run.sh
# Requires: Ollama running at http://localhost:11434

set -e

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
cd "$SCRIPT_DIR/../.."
PROJECT_DIR="$(pwd)"

# Locate alang binary
BINARY="$PROJECT_DIR/output/bin/alang"
if [ ! -f "$BINARY" ]; then
    BINARY="$PROJECT_DIR/build/lang/alang"
fi
if [ ! -f "$BINARY" ]; then
    echo "Error: alang binary not found. Run: bash build.sh"
    exit 1
fi

# Check Ollama availability
if ! curl -sf http://localhost:11434/api/tags > /dev/null 2>&1; then
    echo "Error: Ollama is not running. Start it with: ollama serve"
    exit 1
fi

# Proxy auto-detection for WebSearch (Wikipedia requires HTTPS)
if [ -z "${https_proxy}" ] && [ -z "${HTTPS_PROXY}" ]; then
    for port in 12334 7890 1080 8080 3128; do
        candidate="http://127.0.0.1:${port}"
        if curl -sf --connect-timeout 1 --proxy "$candidate" \
             "http://example.com" > /dev/null 2>&1; then
            export https_proxy="$candidate"
            echo "[run.sh] Using proxy: ${https_proxy}"
            break
        fi
    done
    if [ -z "${https_proxy}" ]; then
        echo "[run.sh] Note: https_proxy not set. WebSearch may fail if HTTPS is blocked."
    fi
fi

# Clear bytecode cache (workaround for known .alc reload bug)
rm -rf "$PROJECT_DIR/.alc"

exec "$BINARY" "$SCRIPT_DIR/repl.al"
