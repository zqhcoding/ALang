#!/bin/bash
# Install A-Lang binary and native modules to system paths
set -e

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
BUILD_DIR="${SCRIPT_DIR}/build"
NET_DIR="${SCRIPT_DIR}/net"
DEPS_DIR="${SCRIPT_DIR}/deps/libhv"

# Destination paths (matching ModuleLoader search order: /usr/lib/alang)
INSTALL_DIR="${DESTDIR:-/usr/local}"
BIN_DIR="${INSTALL_DIR}/bin"
MODULE_DIR="/usr/lib/alang"  # Hardcoded system module path from ModuleLoader

echo "Installing A-Lang to ${INSTALL_DIR}..."
echo "  Module path: ${MODULE_DIR}"

# 1. Build the main alang binary if not already built
if [ ! -f "${BUILD_DIR}/lang/alang" ]; then
  echo "Building alang binary..."
  bash "${SCRIPT_DIR}/build.sh" -i 2>&1 | tail -3
fi

# 2. Build net.so if not already built
if [ ! -f "${NET_DIR}/net.so" ]; then
  echo "Building net.so..."
  bash "${NET_DIR}/build.sh" 2>&1 | tail -3
fi

# 3. Create directories
mkdir -p "${BIN_DIR}" "${MODULE_DIR}"

# 4. Install alang binary
install -m 755 "${BUILD_DIR}/lang/alang" "${BIN_DIR}/alang"
echo "  ${BIN_DIR}/alang"

# 5. Install net.so module to module directory
install -m 755 "${NET_DIR}/net.so" "${MODULE_DIR}/net.so"
echo "  ${MODULE_DIR}/net.so"

# 6. Install libhv.so alongside net.so
if [ -f "${DEPS_DIR}/lib/libhv.so" ]; then
  install -m 755 "${DEPS_DIR}/lib/libhv.so" "${MODULE_DIR}/libhv.so"
  echo "  ${MODULE_DIR}/libhv.so"
fi

# 7. Update rpath on net.so so it can find libhv.so at ${MODULE_DIR}
if command -v patchelf &>/dev/null; then
  patchelf --set-rpath "\$ORIGIN" "${MODULE_DIR}/net.so"
  echo "  Updated rpath on net.so to \$ORIGIN"
else
  echo "  Warning: patchelf not found — install 'patchelf' or set"
  echo "           LD_LIBRARY_PATH=${MODULE_DIR} when running alang"
fi

echo ""
echo "Installation complete."
echo "  alang: ${BIN_DIR}/alang"
echo "  net module: ${MODULE_DIR}/net.so"
echo ""
echo "Usage: alang <file.al>"
echo ""
echo "All native modules in ${MODULE_DIR} are auto-discovered."
echo "Set ALANG_PATH to add extra module search directories."
