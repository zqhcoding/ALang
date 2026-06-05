#!/bin/bash
# Build libnet.so — A-Lang native network module (import as "net")
# Dependencies: libhv (built from source if not installed)

set -e

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
ALANG_DIR="$(dirname "$SCRIPT_DIR")"
DEPS_DIR="${ALANG_DIR}/deps/libhv"

# Build libhv from source if not present
if [ ! -d "${DEPS_DIR}/include/hv" ]; then
  echo "libhv not found, building from source..."
  TMP_DIR=$(mktemp -d)
  git clone https://github.com/ithewei/libhv.git --depth=1 "${TMP_DIR}/libhv"
  mkdir -p "${TMP_DIR}/libhv/build"
  cd "${TMP_DIR}/libhv/build"
  cmake .. -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=ON
  make -j$(nproc)
  make install DESTDIR="${TMP_DIR}/install"
  mkdir -p "${DEPS_DIR}/include" "${DEPS_DIR}/lib"
  cp -r "${TMP_DIR}/install/usr/local/include/hv" "${DEPS_DIR}/include/"
  cp "${TMP_DIR}/install/usr/local/lib/libhv.so" "${DEPS_DIR}/lib/"
  cp "${TMP_DIR}/install/usr/local/lib/libhv.a" "${DEPS_DIR}/lib/"
  rm -rf "${TMP_DIR}"
  echo "libhv built and installed to ${DEPS_DIR}"
fi

echo "Building libnet.so..."
echo "  ENABLE_LIBHV_LOG=${ENABLE_LIBHV_LOG:-not set}"

LIBHV_LOG_FLAG=""
if [ "${ENABLE_LIBHV_LOG}" = "1" ]; then
  LIBHV_LOG_FLAG="-DENABLE_LIBHV_LOG"
  echo "  -> libhv file logging ENABLED (libhv.YYYYMMDD.log will be created)"
else
  echo "  -> libhv file logging DISABLED (use -L in root build.sh to enable)"
fi

g++ -shared -fPIC \
  -o "${SCRIPT_DIR}/libnet.so" \
  -I"${ALANG_DIR}/lang/api" \
  -I"${ALANG_DIR}/net" \
  -I"${DEPS_DIR}/include" \
  ${LIBHV_LOG_FLAG} \
  "${SCRIPT_DIR}/net_module.cc" \
  "${SCRIPT_DIR}/net_adapter.cc" \
  "${SCRIPT_DIR}/net_context.cc" \
  "${SCRIPT_DIR}/net_hv.cc" \
  -L"${DEPS_DIR}/lib" \
  -lhv \
  -Wl,-rpath,"${DEPS_DIR}/lib" \
  -std=c++17 -pthread

echo "libnet.so built successfully at ${SCRIPT_DIR}/libnet.so"

# Install for test suite (need net.so symlink for module loader compatibility)
ln -sf libnet.so "${SCRIPT_DIR}/net.so"
cp "${SCRIPT_DIR}/libnet.so" "${ALANG_DIR}/tests/coroutine/libnet.so"
cp "${SCRIPT_DIR}/libnet.so" "${ALANG_DIR}/tests/net/libnet.so"
ln -sf libnet.so "${ALANG_DIR}/tests/coroutine/net.so"
ln -sf libnet.so "${ALANG_DIR}/tests/net/net.so"
echo "Installed libnet.so to tests/ directories"