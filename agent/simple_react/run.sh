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

# Check Ollama availability (bypass proxy for localhost)
if ! curl -s --noproxy localhost,127.0.0.1 http://localhost:11434/api/tags > /dev/null 2>&1; then
    echo "Error: Ollama is not running. Start it with: ollama serve"
    exit 1
fi

# Proxy auto-detection for WebSearch (Wikipedia requires HTTPS)
# If http_proxy is set but https_proxy is not, reuse the same proxy for HTTPS
if [ -n "${http_proxy}" ] && [ -z "${https_proxy}" ]; then
    export https_proxy="${http_proxy}"
elif [ -n "${HTTP_PROXY}" ] && [ -z "${HTTPS_PROXY}" ]; then
    export HTTPS_PROXY="${HTTP_PROXY}"
fi

# Only probe for proxy when none is set
if [ -z "${http_proxy}" ] && [ -z "${HTTP_PROXY}" ] && \
   [ -z "${https_proxy}" ] && [ -z "${HTTPS_PROXY}" ] && \
   [ -z "${all_proxy}" ] && [ -z "${ALL_PROXY}" ]; then
    for port in 12334 7890 1080 8080 3128; do
        candidate="http://127.0.0.1:${port}"
        # --noproxy '*' to bypass any env-level proxy during detection
        if curl -sf --noproxy '*' --connect-timeout 1 --proxy "$candidate" \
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
