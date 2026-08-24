#!/bin/bash
set -e

VERSION="v0.1"

# Platform detection
OS_TYPE="linux"
case "$(uname -s)" in
    Darwin) OS_TYPE="macos" ;;
    Linux)  OS_TYPE="linux" ;;
    *)      echo "Unsupported OS: $(uname -s)"; exit 1 ;;
esac

# Shared library extension
if [ "$OS_TYPE" = "macos" ]; then
    SHARED_LIB_EXT=".dylib"
else
    SHARED_LIB_EXT=".so"
fi

# Homebrew installs OpenSSL keg-only (not in standard paths), so CMake's
# FindOpenSSL cannot locate it. Point OPENSSL_ROOT_DIR at it on macOS.
if [ "$OS_TYPE" = "macos" ] && [ -z "$OPENSSL_ROOT_DIR" ]; then
    for brew_ssl in /opt/homebrew/opt/openssl@3 /opt/homebrew/opt/openssl /usr/local/opt/openssl@3 /usr/local/opt/openssl; do
        if [ -d "$brew_ssl" ]; then
            export OPENSSL_ROOT_DIR="$brew_ssl"
            break
        fi
    done
fi

##################################################
# Process build options
##################################################
usage()
{
  echo "Usage:"
  echo "bash build.sh [-D] [-d [lexer,parser,compiler,vm,tensor,ops,runtime,py]] [-i] [-h] [-L ON|OFF]"
  echo ""
  echo "Options:"
  echo "    -d Enable log print for specific modules, separated by comma(eg. -d parser,compiler),"
  echo "       default off"
  echo "    -h Print usage"
  echo "    -i Enable increment building, default off"
  echo "    -D Debug version (O0 + debug symbols), default Release version (O3)"
  echo "    -r Enable run tensor, default off"
  echo "    -L ON|OFF Enable/disable libhv file logging (libhv.YYYYMMDD.log), default ON"
  echo "    -A Enable AddressSanitizer (ASAN), default off"
  if [ "$OS_TYPE" = "macos" ]; then
    echo "       On macOS the Python bindings smoke test needs a non-Apple-signed"
    echo "       interpreter (set PYTHON_BIN, e.g. a Homebrew python) because"
    echo "       Apple-signed python blocks the ASan runtime preload."
  fi
}

default_options()
{
    export RUN_TENSOR="-DENABLE_RUN_TENSOR=off"
    export BUILD_TYPE="-DCMAKE_BUILD_TYPE=Release"
    export ASAN=""
}

process_options()
{
    while getopts 'Dd:hirL:A' OPT; do
        case $OPT in
            D)
                # Debug version or not.
                # -D
                export DEBUG="-DDEBUG=on"
                export BUILD_TYPE="-DCMAKE_BUILD_TYPE=Debug";;
            d)
                # Enable log out for modules.
                # -d lexer,parser,compiler,vm,ir,rt,py
                OPTARGS=(${OPTARG//,/ })
                for ARG in ${OPTARGS[@]}
                do
                    export DEBUG_LOG_OUT="$DEBUG_LOG_OUT -DDEBUG_LOG_OUT_$ARG=on"
                done
                ;;
            i) export INC_BUILD=1;;
            r) export RUN_TENSOR="-DENABLE_RUN_TENSOR=on";;
            L) export ENABLE_LIBHV_LOG="$OPTARG";;
            A)
                # AddressSanitizer
                export DEBUG="-DDEBUG=on"
                export BUILD_TYPE="-DCMAKE_BUILD_TYPE=Debug"
                export ASAN="-DENABLE_ASAN=on";;
            h)
                usage
                exit 0
                ;;
            ?)
                usage
                exit 1
                ;;
        esac
    done
}

default_options
process_options $@
LANG_CMAKE_ARGS="${LANG_CMAKE_ARGS} -DLANG_VERSION=${VERSION} $BUILD_TYPE $DEBUG $DEBUG_LOG_OUT $RUN_TENSOR $ASAN"
# CMake 4.x removed compatibility with projects requiring CMake < 3.5.
# Allow fetched subprojects (pcre2, cJSON, libhv) that declare old
# minimum versions to still configure.
LANG_CMAKE_ARGS="${LANG_CMAKE_ARGS} -DCMAKE_POLICY_VERSION_MINIMUM=3.5"
PY_CMAKE_ARGS="${PY_CMAKE_ARGS} $BUILD_TYPE $DEBUG $DEBUG_LOG_OUT $RUN_TENSOR $ASAN"
# ENABLE_LIBHV_LOG env var is exported by -L flag; cmake reads it directly.

# When PYTHON_BIN is set, build the _py extension for that exact interpreter
# (general override; on macOS it is required for ASan builds because Apple-signed
# interpreters strip DYLD_INSERT_LIBRARIES and cannot preload the ASan runtime).
if [ -n "$PYTHON_BIN" ]; then
    LANG_CMAKE_ARGS="${LANG_CMAKE_ARGS} -DPYTHON_EXECUTABLE=${PYTHON_BIN}"
    PY_CMAKE_ARGS="${PY_CMAKE_ARGS} -DPYTHON_EXECUTABLE=${PYTHON_BIN}"
fi

##################################################
# Prepare source and build directories
##################################################
CURRENT_PATH=$(pwd)
SCRIPT_PATH=$(cd "$(dirname "$0")" && pwd)

LANG_PATH=$CURRENT_PATH
BUILD_DIR=$CURRENT_PATH/build
OUTPUT_DIR="${CURRENT_PATH}/output"
AGENT_DIR="${CURRENT_PATH}/agent/lama/.al"

# When ASAN is enabled, wrap al/python invocations with LD_PRELOAD (Linux) or
# DYLD_INSERT_LIBRARIES (macOS) so the ASan runtime is loaded before any
# dlopen'd shared libraries (avoids "ASan runtime does not come first in
# initial library list" error).
ASAN_ENV=""
ASAN_VAR=""
ASAN_LIB=""
# Honor the -A flag, but also keep the LD_PRELOAD wrapper sticky across
# incremental builds: if the existing build cache is ASan-enabled, test
# invocations must still preload the ASan runtime even when -A is not passed
# again (running `bash build.sh -i` after `bash build.sh -A` would otherwise
# load ASan-linked _py.so without a preloaded runtime and abort). Only applies
# to incremental builds; a full build wipes the cache and rebuilds per the
# flags actually passed.
if [ -z "$ASAN" ] && [ -n "$INC_BUILD" ] && [ -f "${BUILD_DIR}/CMakeCache.txt" ] && \
   grep -qi "^ENABLE_ASAN:BOOL=ON$" "${BUILD_DIR}/CMakeCache.txt"; then
    ASAN="-DENABLE_ASAN=on"
    echo "-- Detected ASan-enabled build cache; preloading ASan runtime for test invocations"
fi
if [ -n "$ASAN" ]; then
    if [ "$OS_TYPE" = "macos" ]; then
        ASAN_VAR="DYLD_INSERT_LIBRARIES"
        if [ -n "$ASAN_LIB_PATH" ]; then
            ASAN_LIB="$ASAN_LIB_PATH"
        else
            ASAN_LIB=$(clang -print-file-name=libclang_rt.asan_osx_dynamic.dylib 2>/dev/null || true)
        fi
    else
        ASAN_VAR="LD_PRELOAD"
        if [ -n "$ASAN_LIB_PATH" ]; then
            ASAN_LIB="$ASAN_LIB_PATH"
        else
            ASAN_LIB=$(gcc -print-file-name=libasan.so 2>/dev/null || true)
        fi
    fi
    if [ -z "$ASAN_LIB" ] || [ ! -f "$ASAN_LIB" ]; then
        echo "error: ASan enabled but ASan runtime library not found." >&2
        echo "  Detection command output: '${ASAN_LIB}'" >&2
        if [ "$OS_TYPE" = "macos" ]; then
            echo "  Install Xcode Command Line Tools (clang should report libclang_rt.asan_osx_dynamic.dylib)." >&2
        else
            echo "  Install libasan (e.g. 'sudo apt install libasan8') or set ASAN_LIB_PATH." >&2
        fi
        echo "  If your toolchain reports a different ASan runtime, set ASAN_LIB_PATH to its location." >&2
        exit 1
    fi
    # On macOS the interceptor self-check false-positives when ASan-instrumented
    # dylibs (_py.so, liblang.dylib) are loaded lazily into a non-ASan host
    # process (e.g. python import), aborting with "Interceptors are not working".
    # verify_interceptors=0 disables only that startup verification; interception
    # and actual detection are unaffected.
    ASAN_OPTIONS="detect_odr_violation=0"
    if [ "$OS_TYPE" = "macos" ]; then
        ASAN_OPTIONS="verify_interceptors=0:${ASAN_OPTIONS}"
    fi
    ASAN_ENV="env $ASAN_VAR=$ASAN_LIB ASAN_OPTIONS=$ASAN_OPTIONS LSAN_OPTIONS=exitcode=0"
fi
ALANG_RUN="$ASAN_ENV $OUTPUT_DIR/bin/al"

# Make sure the build directory exists
make_sure_build_dir()
{
    if [ -d "$1" ]; then
        echo "$1 already exists."
    else
        mkdir -p $1
    fi

    if [ ! -d "$1" ]; then
        echo "error: $1 NOT exists."
        return
    fi
}
make_sure_build_dir $BUILD_DIR


##################################################
# Make alang & py execution and shared library
##################################################
cd $BUILD_DIR
if [[ $INC_BUILD != 1 ]]; then
    shopt -s nullglob
    rm -rf $BUILD_DIR/*
    shopt -u nullglob
    cmake $LANG_PATH $LANG_CMAKE_ARGS $PY_CMAKE_ARGS
fi
make


##################################################
# Compile stdlib .al modules to .alc
##################################################
echo "=============================="
echo "Compiling stdlib modules..."
echo "=============================="
STDLIB_DIR="${CURRENT_PATH}/stdlib"
if [ -d "$STDLIB_DIR" ]; then
  mkdir -p "${BUILD_DIR}/stdlib"
  for al_file in "$STDLIB_DIR"/*.al; do
    [ -f "$al_file" ] || continue
    module_name=$(basename "$al_file" .al)
    echo "  Compiling stdlib module: $module_name"
    # Create a temporary directory with all native modules for ALANG_PATH
    STDLIB_NATIVE_DIR="${BUILD_DIR}/stdlib_native"
    mkdir -p "$STDLIB_NATIVE_DIR"
    for lib_file in "${BUILD_DIR}/modules/"*/lib*"${SHARED_LIB_EXT}"; do
      [ -f "$lib_file" ] && cp "$lib_file" "$STDLIB_NATIVE_DIR/"
    done
    # Also copy libhv if it exists (dependency of http module)
    if [ -f "${BUILD_DIR}/lib/libhv${SHARED_LIB_EXT}" ]; then
      cp "${BUILD_DIR}/lib/libhv${SHARED_LIB_EXT}" "$STDLIB_NATIVE_DIR/"
    elif [ -f "${BUILD_DIR}/modules/http/libhv-src/lib/libhv${SHARED_LIB_EXT}" ]; then
      cp "${BUILD_DIR}/modules/http/libhv-src/lib/libhv${SHARED_LIB_EXT}" "$STDLIB_NATIVE_DIR/"
    fi
    export ALANG_PATH="$STDLIB_NATIVE_DIR"
    $ASAN_ENV "${BUILD_DIR}/lang/al" "$al_file" 2>/dev/null || true
    unset ALANG_PATH
    # Find the generated .alc cache (standard location: alongside source or in cache structure)
    alc_found=""
    # Search in standard cache path structure: .alc/<module_name>/<module_name>.alc relative to source
    for alc_candidate in $(find "$STDLIB_DIR" -name "${module_name}.alc" -type f 2>/dev/null); do
      alc_found="$alc_candidate"
      break
    done
    # Also search in current directory (some cache structures use cwd)
    if [ -z "$alc_found" ]; then
      for alc_candidate in $(find . -path "*/${module_name}.alc" -type f -newer "$al_file" 2>/dev/null); do
        alc_found="$alc_candidate"
        break
      done
    fi
    if [ -n "$alc_found" ]; then
      cp "$alc_found" "${BUILD_DIR}/stdlib/${module_name}.alc"
      echo "  Found .alc: $alc_found"
    else
      echo "  Warning: .alc not found for $module_name, skipping"
    fi
  done
fi


##################################################
# Collect artifacts
##################################################

collect_to_dir() {
  local target_dir="$1"
  local need_patchelf="$2"

  # Clean target directory before copy
  rm -rf "${target_dir:?}/"* || true

  mkdir -p "${target_dir}/bin" "${target_dir}/lib"

  # Copy al binary and create alang symlink
  cp "${BUILD_DIR}/lang/al" "${target_dir}/bin/al"
  ln -sf "al" "${target_dir}/bin/alang"

  # Copy native modules + libhv dependency
  cp "${BUILD_DIR}/modules/socket/libsocket${SHARED_LIB_EXT}" "${target_dir}/lib/libsocket${SHARED_LIB_EXT}"
  cp "${BUILD_DIR}/modules/http/libhttp${SHARED_LIB_EXT}" "${target_dir}/lib/libhttp${SHARED_LIB_EXT}"
  cp "${BUILD_DIR}/modules/re/libre${SHARED_LIB_EXT}" "${target_dir}/lib/libre${SHARED_LIB_EXT}"
  cp "${BUILD_DIR}/modules/math/libmath${SHARED_LIB_EXT}" "${target_dir}/lib/libmath${SHARED_LIB_EXT}"
  cp "${BUILD_DIR}/modules/array/libarray${SHARED_LIB_EXT}" "${target_dir}/lib/libarray${SHARED_LIB_EXT}"
  cp "${BUILD_DIR}/modules/fs/libfs${SHARED_LIB_EXT}" "${target_dir}/lib/libfs${SHARED_LIB_EXT}"
  cp "${BUILD_DIR}/modules/time/libtime${SHARED_LIB_EXT}" "${target_dir}/lib/libtime${SHARED_LIB_EXT}"
  cp "${BUILD_DIR}/modules/os/libos${SHARED_LIB_EXT}" "${target_dir}/lib/libos${SHARED_LIB_EXT}"
  cp "${BUILD_DIR}/modules/json/libjson${SHARED_LIB_EXT}" "${target_dir}/lib/libjson${SHARED_LIB_EXT}"
  cp "${BUILD_DIR}/modules/pty/libpty${SHARED_LIB_EXT}" "${target_dir}/lib/libpty${SHARED_LIB_EXT}"
  cp "${BUILD_DIR}/modules/sys/libsys${SHARED_LIB_EXT}" "${target_dir}/lib/libsys${SHARED_LIB_EXT}"
  cp "${BUILD_DIR}/modules/debug/libdebug${SHARED_LIB_EXT}" "${target_dir}/lib/libdebug${SHARED_LIB_EXT}"
  cp "${BUILD_DIR}/modules/path/libpath${SHARED_LIB_EXT}" "${target_dir}/lib/libpath${SHARED_LIB_EXT}"

  # libhv is built by FetchContent or from http module's libhv-src
  if [ -f "${BUILD_DIR}/lib/libhv${SHARED_LIB_EXT}" ]; then
    cp "${BUILD_DIR}/lib/libhv${SHARED_LIB_EXT}" "${target_dir}/lib/libhv${SHARED_LIB_EXT}"
  elif [ -f "${BUILD_DIR}/modules/http/libhv-src/lib/libhv${SHARED_LIB_EXT}" ]; then
    cp "${BUILD_DIR}/modules/http/libhv-src/lib/libhv${SHARED_LIB_EXT}" "${target_dir}/lib/libhv${SHARED_LIB_EXT}"
  fi

  # Copy OpenSSL shared libraries (dependencies of libhv/libhttp)
  # Derive OpenSSL root from CMake cache OPENSSL_INCLUDE_DIR
  openssl_root=""
  if [ -f "${BUILD_DIR}/CMakeCache.txt" ]; then
    inc_dir=$(grep "^OPENSSL_INCLUDE_DIR:PATH=" "${BUILD_DIR}/CMakeCache.txt" 2>/dev/null | head -1 | cut -d= -f2-)
    if [ -n "$inc_dir" ]; then
      openssl_root=$(dirname "$(dirname "$inc_dir")")
    fi
  fi

  # Platform-specific OpenSSL library search paths
  openssl_search_paths=()
  if [ -n "$openssl_root" ]; then
    openssl_search_paths+=("$openssl_root/lib" "$openssl_root")
  fi

  if [ "$OS_TYPE" = "macos" ]; then
    # Homebrew OpenSSL (keg-only, not in standard paths)
    if command -v brew &>/dev/null; then
      brew_prefix=$(brew --prefix openssl 2>/dev/null || true)
      if [ -n "$brew_prefix" ] && [ -d "$brew_prefix/lib" ]; then
        openssl_search_paths+=("$brew_prefix/lib")
      fi
    fi
    openssl_search_paths+=("/opt/homebrew/opt/openssl/lib" "/usr/local/opt/openssl/lib")
    # macOS dylib naming: libcrypto.3.dylib, libssl.3.dylib
    openssl_lib_patterns=("libcrypto.*.dylib" "libssl.*.dylib")
  else
    # Linux: check common multiarch paths
    openssl_search_paths+=(
      "/usr/lib/x86_64-linux-gnu"
      "/usr/lib64"
      "/usr/lib"
      "/usr/local/lib"
    )
    # Linux .so naming: libcrypto.so.3, libssl.so.3
    openssl_lib_patterns=("libcrypto.so.*" "libssl.so.*")
  fi

  openssl_copied=""
  for dir in "${openssl_search_paths[@]}"; do
    [ -d "$dir" ] || continue
    for pattern in "${openssl_lib_patterns[@]}"; do
      for src in "${dir}"/${pattern}; do
        [ -f "$src" ] || continue
        lib_name=$(basename "$src")
        # Skip versioned symlinks (only copy the real file)
        dest="${target_dir}/lib/${lib_name}"
        if [ ! -f "$dest" ]; then
          cp -H "$src" "$dest"
          openssl_copied="${openssl_copied} ${lib_name}"
        fi
      done
    done
  done

  if [ -n "$openssl_copied" ]; then
    echo "  (OpenSSL libraries included:${openssl_copied})"
  else
    echo "  WARNING: OpenSSL libraries not found; http module may fail if OpenSSL is not installed on target" >&2
  fi

  # Fix RPATH so libhttp finds libhv alongside at runtime
  if [ "$need_patchelf" = "yes" ]; then
    if [ "$OS_TYPE" = "macos" ] && command -v install_name_tool &>/dev/null; then
      install_name_tool -change "@rpath/libhv.dylib" "@loader_path/libhv.dylib" "${target_dir}/lib/libhttp${SHARED_LIB_EXT}" 2>/dev/null || true
    elif command -v patchelf &>/dev/null; then
      patchelf --set-rpath '$ORIGIN' "${target_dir}/lib/libhttp${SHARED_LIB_EXT}"
    fi
  fi

  # Copy stdlib .alc modules (A-Lang source-based builtin modules)
  if [ -d "${BUILD_DIR}/stdlib" ]; then
    for alc in "${BUILD_DIR}/stdlib/"*.alc; do
      [ -f "$alc" ] && cp "$alc" "${target_dir}/lib/"
    done
  fi

  # Copy spec with version suffix
  cp "${CURRENT_PATH}/A_LANG_SPECIFICATION.md" "${target_dir}/A_LANG_SPECIFICATION_${VERSION}.md"

  echo "  ${target_dir}/bin/al"
  echo "  ${target_dir}/bin/alang -> al"
  echo "  ${target_dir}/A_LANG_SPECIFICATION_${VERSION}.md"
}

echo "=============================="
echo "Collecting artifacts..."
echo "=============================="

# Collect to output/
collect_to_dir "${OUTPUT_DIR}" "yes"

# Collect to agent/lama/.al/
collect_to_dir "${AGENT_DIR}" "yes"

if [ -f "${BUILD_DIR}/lib/libhv${SHARED_LIB_EXT}" ]; then
  echo "  (libhv${SHARED_LIB_EXT} included)"
else
  echo "  Warning: libhv${SHARED_LIB_EXT} not found in build tree, skipping copy" >&2
fi

echo "=============================="


##################################################
# Run essential test
##################################################
# Run al test
echo "=============================="
echo "Run al execution test cases:"
echo "# 1/2: ./al sample/fibonacci_20.al"
$ALANG_RUN $LANG_PATH/lang/sample/fibonacci_20.al
echo "# 2/2: ./al sample/llm_sample.al"
$ALANG_RUN $LANG_PATH/lang/sample/llm_sample.al
echo "=============================="

# Run apy test
echo "=============================="
echo "Run py test case:"
echo "python check_api.py"
echo "=============================="
export PYTHONPATH=$BUILD_DIR/py:$LANG_PATH/py/python
echo "PYTHONPATH=$PYTHONPATH"
# Prefer 'python'; fall back to 'python3' where only python3 exists (e.g., macOS).
PYTHON_BIN="${PYTHON_BIN:-}"
if [ -z "$PYTHON_BIN" ]; then
    # Prefer the interpreter that _py was actually built against (persisted in
    # the CMake cache), so the smoke test stays consistent across incremental
    # rebuilds instead of silently drifting to a differently-versioned python.
    cached_py=$(grep -m1 "^PYTHON_EXECUTABLE:FILEPATH=" "${BUILD_DIR}/CMakeCache.txt" 2>/dev/null | cut -d= -f2-)
    if [ -n "$cached_py" ] && [ -x "$cached_py" ]; then
        PYTHON_BIN="$cached_py"
    elif command -v python &>/dev/null; then
        PYTHON_BIN="python"
    elif command -v python3 &>/dev/null; then
        PYTHON_BIN="python3"
    fi
fi
if [ -z "$PYTHON_BIN" ]; then
    echo "error: python not found (needed for check_api.py)" >&2
    exit 1
fi
# On macOS, ASan-instrumented extension modules can only load into
# interpreters that honor DYLD_INSERT_LIBRARIES, i.e. not Apple-signed ones.
# Detect that up front and give an actionable error instead of the cryptic
# dyld "Sanitizer load violates platform policy" crash.
if [ -n "$ASAN" ] && [ "$OS_TYPE" = "macos" ]; then
    if codesign -dv "$PYTHON_BIN" 2>&1 | grep -q "Platform identifier"; then
        echo "error: ASan build cannot run check_api.py with Apple-signed Python: $PYTHON_BIN" >&2
        echo "  macOS strips DYLD_INSERT_LIBRARIES for Apple-signed interpreters, so the" >&2
        echo "  ASan runtime cannot be preloaded into python." >&2
        echo "  Use a non-Apple-signed interpreter (Homebrew, python.org, or pyenv), e.g.:" >&2
        echo "    PYTHON_BIN=/opt/homebrew/bin/python3 bash build.sh -A" >&2
        exit 1
    fi
fi
$ASAN_ENV $PYTHON_BIN $LANG_PATH/py/python/check_api.py

echo "=============================="