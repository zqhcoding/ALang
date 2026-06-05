#!/bin/bash
# Install A-Lang binary and native modules to system paths
# Run from project root:  bash install.sh
# Or from output/:       sudo bash install.sh
set -e

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"

# Detect if running from output/ directory or project root
if [ -f "${SCRIPT_DIR}/bin/alang" ] && [ -f "${SCRIPT_DIR}/lib/libnet.so" ]; then
  # Running from output/ directory
  ALANG_BIN="${SCRIPT_DIR}/bin/alang"
  MODULE_DIR="${SCRIPT_DIR}/lib"
  MODULE_RE_DIR="${SCRIPT_DIR}/lib"
elif [ -f "${SCRIPT_DIR}/build/lang/alang" ] && [ -f "${SCRIPT_DIR}/modules/net/libnet.so" ]; then
  # Running from project root
  ALANG_BIN="${SCRIPT_DIR}/build/lang/alang"
  MODULE_DIR="${SCRIPT_DIR}/modules/net"
  MODULE_RE_DIR="${SCRIPT_DIR}/modules/re"
else
  echo "Error: cannot find alang binary or native modules"
  echo "Run build.sh first, then run install.sh from project root or output/ directory"
  exit 1
fi

# Destination paths
BIN_DIR="${DESTDIR:-/usr/local}/bin"
SYS_LIB_DIR="/usr/lib/alang"  # Hardcoded in ModuleLoader as /usr/lib/alang
STANDALONE_LIB_DIR="lib"       # Relative to binary: binary_dir/lib/

echo "Installing A-Lang..."
echo "  Binary: ${ALANG_BIN} → ${BIN_DIR}/alang"
echo "  Module: ${MODULE_DIR}/libnet.so → ${SYS_LIB_DIR}/libnet.so"
echo "  Module: ${MODULE_RE_DIR}/libre.so → ${SYS_LIB_DIR}/libre.so"

# Create directories
mkdir -p "${BIN_DIR}" "${SYS_LIB_DIR}"

# Install alang binary
install -m 755 "${ALANG_BIN}" "${BIN_DIR}/alang"

# Install libnet.so to system module path
install -m 755 "${MODULE_DIR}/libnet.so" "${SYS_LIB_DIR}/libnet.so"

# Install libre.so to system module path (PCRE2 statically linked, no extra rpath needed)
install -m 755 "${MODULE_RE_DIR}/libre.so" "${SYS_LIB_DIR}/libre.so"

# Install libhv.so alongside
if [ -f "${MODULE_DIR}/libhv.so" ]; then
  install -m 755 "${MODULE_DIR}/libhv.so" "${SYS_LIB_DIR}/libhv.so"
fi

# Update rpath on libnet.so so it can find libhv.so alongside
if command -v patchelf &>/dev/null; then
  patchelf --set-rpath '$ORIGIN' "${SYS_LIB_DIR}/libnet.so"
fi

echo ""
echo "Installation complete."
echo "  alang: ${BIN_DIR}/alang"
echo "  net module: ${SYS_LIB_DIR}/libnet.so"
echo "  re module:  ${SYS_LIB_DIR}/libre.so"
echo ""
echo "Usage: alang <file.al>"
echo "Example: alang my_program.al"
