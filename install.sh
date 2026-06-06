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
  LIB_DIR="${SCRIPT_DIR}/lib"
elif [ -f "${SCRIPT_DIR}/build/lang/alang" ] && [ -f "${SCRIPT_DIR}/output/lib/libnet.so" ]; then
  # Running from project root
  ALANG_BIN="${SCRIPT_DIR}/output/bin/alang"
  LIB_DIR="${SCRIPT_DIR}/output/lib"
else
  echo "Error: cannot find alang binary or native modules"
  echo "Run build.sh first, then run install.sh from project root or output/ directory"
  exit 1
fi

# Destination paths
BIN_DIR="${DESTDIR:-/usr/local}/bin"
SYS_LIB_DIR="/usr/lib/alang"  # Hardcoded in ModuleLoader as /usr/lib/alang
STANDALONE_LIB_DIR="lib"       # Relative to binary: binary_dir/lib/

# Native module .so files
MODULES="libnet.so libre.so libmath.so libfs.so libtime.so libos.so libjson.so"

echo "Installing A-Lang..."
echo "  Binary: ${ALANG_BIN} → ${BIN_DIR}/alang"
for mod in ${MODULES}; do
  echo "  Module: ${LIB_DIR}/${mod} → ${SYS_LIB_DIR}/${mod}"
done

# Create directories
mkdir -p "${BIN_DIR}" "${SYS_LIB_DIR}"

# Install alang binary
install -m 755 "${ALANG_BIN}" "${BIN_DIR}/alang"

# Install all native modules
for mod in ${MODULES}; do
  if [ -f "${LIB_DIR}/${mod}" ]; then
    install -m 755 "${LIB_DIR}/${mod}" "${SYS_LIB_DIR}/${mod}"
  else
    echo "  Warning: ${mod} not found, skipping"
  fi
done

# Update rpath on libnet.so so it can find libhv.so alongside
if [ -f "${SYS_LIB_DIR}/libnet.so" ] && command -v patchelf &>/dev/null; then
  patchelf --set-rpath '$ORIGIN' "${SYS_LIB_DIR}/libnet.so"
fi

echo ""
echo "Installation complete."
echo "  alang: ${BIN_DIR}/alang"
echo "  Modules: ${SYS_LIB_DIR}/"
echo ""
echo "Usage: alang <file.al>"
echo "Example: alang my_program.al"
