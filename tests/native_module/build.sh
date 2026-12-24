#!/bin/bash
# Build the test native module for ALang
# Usage: bash build.sh

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
ALANG_ROOT="$(cd "$SCRIPT_DIR/../.." && pwd)"
API_DIR="$ALANG_ROOT/lang/api"

# Platform detection
OS_TYPE="linux"
case "$(uname -s)" in
    Darwin) OS_TYPE="macos" ;;
    Linux)  OS_TYPE="linux" ;;
    *)      echo "Unsupported OS: $(uname -s)"; exit 1 ;;
esac

SHARED_LIB_EXT=".so"
if [ "$OS_TYPE" = "macos" ]; then
    SHARED_LIB_EXT=".dylib"
fi

echo "Building test_native_mod${SHARED_LIB_EXT}..."

c++ -shared -fPIC -o "$SCRIPT_DIR/test_native_mod${SHARED_LIB_EXT}" \
    "$SCRIPT_DIR/test_native_mod.cc" \
    -I"$API_DIR" \
    -Wall -Werror

if [ $? -eq 0 ]; then
  echo "Success: $SCRIPT_DIR/test_native_mod${SHARED_LIB_EXT}"
else
  echo "Failed to build test_native_mod${SHARED_LIB_EXT}"
  exit 1
fi

echo "Building api_probe_mod${SHARED_LIB_EXT}..."

c++ -shared -fPIC -o "$SCRIPT_DIR/api_probe_mod${SHARED_LIB_EXT}" \
    "$SCRIPT_DIR/api_probe_mod.cc" \
    -I"$API_DIR" \
    -Wall -Werror

if [ $? -eq 0 ]; then
  echo "Success: $SCRIPT_DIR/api_probe_mod${SHARED_LIB_EXT}"
else
  echo "Failed to build api_probe_mod${SHARED_LIB_EXT}"
  exit 1
fi

# The C11 module compiles as C: the module API header is valid C11.
echo "Building c_probe_mod${SHARED_LIB_EXT}..."

cc -std=c11 -shared -fPIC -o "$SCRIPT_DIR/c_probe_mod${SHARED_LIB_EXT}" \
    "$SCRIPT_DIR/c_probe_mod.c" \
    -I"$API_DIR" \
    -Wall -Werror

if [ $? -eq 0 ]; then
  echo "Success: $SCRIPT_DIR/c_probe_mod${SHARED_LIB_EXT}"
else
  echo "Failed to build c_probe_mod${SHARED_LIB_EXT}"
  exit 1
fi