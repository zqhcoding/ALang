#!/bin/bash
# Build the test native module (.so) for A-Lang
# Usage: bash build.sh

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
ALANG_ROOT="$(cd "$SCRIPT_DIR/../.." && pwd)"
API_DIR="$ALANG_ROOT/lang/api"

echo "Building test_native_mod.so..."

g++ -shared -fPIC -o "$SCRIPT_DIR/test_native_mod.so" \
    "$SCRIPT_DIR/test_native_mod.cc" \
    -I"$API_DIR" \
    -Wall -Werror

if [ $? -eq 0 ]; then
  echo "Success: $SCRIPT_DIR/test_native_mod.so"
else
  echo "Failed to build test_native_mod.so"
  exit 1
fi