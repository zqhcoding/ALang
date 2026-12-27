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
  echo "bash build.sh [-D] [-i] [-h] [-L ON|OFF]"
  echo ""
  echo "Options:"
  echo "    -h Print usage"
  echo "    -i Enable increment building, default off"
  echo "    -D Debug version (O0 + debug symbols), default Release version (O3)"
    echo "    -r Enable run tensor, default off"
    echo "    -y Enable the Python embedding build (apy/_py host module + check_api canary), default off"
    echo "    -L ON|OFF Enable/disable libhv file logging (libhv.YYYYMMDD.log), default ON"
    echo "    -A Enable AddressSanitizer (ASAN), default off"
    echo "    -T Enable ThreadSanitizer (TSAN), default off (Linux x86_64 only)"
    echo "    -N Collector-less build (ALANG_NO_COLLECTORS): strips the cycle/full"
    echo "       collectors and the root walk; pure-RC runtime only. Default off."
    echo ""
    echo "Environment variables:"
    echo "    BUNDLE_OPENSSL=1   Linux only: copy OpenSSL libs into target/lib (default:"
    echo "                       verify-only — fail if deps are unresolvable).  Has no"
    echo "                       effect on macOS (always bundles) or Windows (see build.ps1)."
  if [ "$OS_TYPE" = "macos" ]; then
    echo "       On macOS the Python bindings smoke test needs a non-Apple-signed"
    echo "       interpreter (set PYTHON_BIN, e.g. a Homebrew python) because"
    echo "       Apple-signed python blocks the ASan runtime preload."
  fi
}

default_options()
{
    export RUN_TENSOR="-DENABLE_RUN_TENSOR=off"
    export ENABLE_PY="-DENABLE_PY=off"
    export BUILD_TYPE="-DCMAKE_BUILD_TYPE=Release"
    export ASAN=""
    export TSAN=""
    export NO_COLLECTORS=""
}

process_options()
{
    while getopts 'DhirLyATN' OPT; do
        case $OPT in
            D)
                # Debug version or not.
                # -D
                export DEBUG="-DDEBUG=on"
                export BUILD_TYPE="-DCMAKE_BUILD_TYPE=Debug";;
            i) export INC_BUILD=1;;
            r) export RUN_TENSOR="-DENABLE_RUN_TENSOR=on";;
            y) export ENABLE_PY="-DENABLE_PY=on";;
            L) export ENABLE_LIBHV_LOG="$OPTARG";;
            A)
                # AddressSanitizer
                export DEBUG="-DDEBUG=on"
                export BUILD_TYPE="-DCMAKE_BUILD_TYPE=Debug"
                export ASAN="-DENABLE_ASAN=on";;
            T)
                # ThreadSanitizer (Linux x86_64 only)
                export DEBUG="-DDEBUG=on"
                export BUILD_TYPE="-DCMAKE_BUILD_TYPE=Debug"
                export TSAN="-DENABLE_TSAN=on";;
            N)
                # Collector-less build (pure RC runtime)
                export NO_COLLECTORS="-DALANG_NO_COLLECTORS=on";;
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
LANG_CMAKE_ARGS="${LANG_CMAKE_ARGS} -DLANG_VERSION=${VERSION} $BUILD_TYPE $DEBUG $RUN_TENSOR $ENABLE_PY $ASAN $TSAN $NO_COLLECTORS"
# CMake 4.x removed compatibility with projects requiring CMake < 3.5.
# Allow fetched subprojects (pcre2, cJSON, libhv) that declare old
# minimum versions to still configure.
LANG_CMAKE_ARGS="${LANG_CMAKE_ARGS} -DCMAKE_POLICY_VERSION_MINIMUM=3.5"
# Linux modules resolve sibling dependencies (libhv.so next to libhttp.so)
# through a relative runpath, and the packed app resolves its bundled C++
# runtime from the extraction directory. An absolute build-tree runpath only
# works on the build machine, so the packed app would fail to load its
# libraries after extraction. $ORIGIN keeps the same-directory lookup working
# both in the build tree and in the extracted payload.
if [ "$OS_TYPE" = "linux" ]; then
    LANG_CMAKE_ARGS="${LANG_CMAKE_ARGS} -DCMAKE_BUILD_RPATH=\$ORIGIN"
fi
PY_CMAKE_ARGS="${PY_CMAKE_ARGS} $BUILD_TYPE $DEBUG $RUN_TENSOR $ASAN $TSAN"
# ENABLE_LIBHV_LOG env var is exported by -L flag; cmake reads it directly.

# When PYTHON_BIN is set, build the _py extension for that exact interpreter
# (general override; on macOS it is required for ASan builds because Apple-signed
# interpreters strip DYLD_INSERT_LIBRARIES and cannot preload the ASan runtime).
# ASan builds on macOS need a non-Apple-signed interpreter: discover one on
# PATH up front so _py is BUILT against it (the CMakeCache persists the choice
# for the smoke test) instead of failing at the check_api step.
if [ -n "$ASAN" ] && [ "$OS_TYPE" = "macos" ] && [ -z "$PYTHON_BIN" ]; then
    alt_py=""
    savedIFS="$IFS"
    IFS=":"
    for dir in $PATH; do
        [ -n "$dir" ] && [ -x "$dir/python3" ] || continue
        cand="$dir/python3"
        if ! codesign -dv "$cand" 2>&1 | grep -q "Platform identifier"; then
            alt_py="$cand"
            break
        fi
    done
    IFS="$savedIFS"
    if [ -n "$alt_py" ]; then
        echo "-- ASan: using non-Apple-signed python for _py/check_api: $alt_py"
        PYTHON_BIN="$alt_py"
    fi
fi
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

# Point core.hooksPath at the tracked hooks so cloned repos get the same
# commit-msg / pre-commit enforcement after their first build (idempotent).
if command -v git >/dev/null 2>&1; then
    git config core.hooksPath .githooks 2>/dev/null || true
    chmod +x .githooks/commit-msg .githooks/pre-commit 2>/dev/null || true
fi

# When ASAN is enabled, wrap al/python invocations with LD_PRELOAD (Linux) or
# DYLD_INSERT_LIBRARIES (macOS) so the ASan runtime is loaded before any
# dlopen'd shared libraries (avoids "ASan runtime does not come first in
# initial library list" error).
ASAN_ENV=""
ASAN_VAR=""
ASAN_LIB=""
# Honor the -A flag, but also keep instrumented builds sticky across
# incremental builds: if the existing build cache is ASan-enabled, keep the
# flag on even when -A is not passed again, so a plain `bash build.sh -i`
# does not flip the flavor under the cache. Only applies to incremental
# builds; a full build wipes the cache and rebuilds per the flags actually
# passed.
if [ -z "$ASAN" ] && [ -n "$INC_BUILD" ] && [ -f "${BUILD_DIR}/CMakeCache.txt" ] && \
   grep -qi "^ENABLE_ASAN:BOOL=ON$" "${BUILD_DIR}/CMakeCache.txt"; then
    ASAN="-DENABLE_ASAN=on"
    echo "-- Detected ASan-enabled build cache; keeping AddressSanitizer on"
fi
if [ -z "$TSAN" ] && [ -n "$INC_BUILD" ] && [ -f "${BUILD_DIR}/CMakeCache.txt" ] && \
   grep -qi "^ENABLE_TSAN:BOOL=ON$" "${BUILD_DIR}/CMakeCache.txt"; then
    TSAN="-DENABLE_TSAN=on"
    echo "-- Detected TSan-enabled build cache; keeping ThreadSanitizer on"
fi
# Incremental builds reuse the cache's build type: an -i invocation after an
# ASan/Debug build keeps producing instrumented binaries, which silently
# invalidates timing comparisons (benchmarks, perf work). Warn loudly.
if [ -n "$INC_BUILD" ] && [ -f "${BUILD_DIR}/CMakeCache.txt" ]; then
    CACHED_TYPE=$(grep -m1 "^CMAKE_BUILD_TYPE:" "${BUILD_DIR}/CMakeCache.txt" | cut -d= -f2)
    WANT_TYPE=$(echo "$BUILD_TYPE" | sed 's/.*CMAKE_BUILD_TYPE=//')
    if [ -n "$CACHED_TYPE" ] && [ "$CACHED_TYPE" != "$WANT_TYPE" ]; then
        echo "-- WARNING: incremental build keeps cache type '$CACHED_TYPE', not '$WANT_TYPE'." >&2
        echo "   Timings from this binary are NOT comparable with '$WANT_TYPE' builds." >&2
        echo "   Run a full 'bash build.sh' to rebuild as $WANT_TYPE." >&2
    fi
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
# The bundled sanitizer runtime copy sits in bin/ next to the executable and
# every image in the layout carries @executable_path as its FIRST rpath, so
# the @rpath sanitizer dependency of the binary AND of every module resolves
# to that one file: the runtime is resident from process launch, before any
# dlopen, and all images share a single instance. al invocations therefore
# need no library preload; the preload wrapper stays only for foreign hosts
# (python check_api) whose rpaths cannot reach the bundled copy.
AL_RUN_ENV=""
if [ -n "$ASAN" ]; then
    AL_RUN_ENV="env ASAN_OPTIONS=$ASAN_OPTIONS LSAN_OPTIONS=exitcode=0"
fi
AL_RUN="$AL_RUN_ENV $OUTPUT_DIR/bin/al"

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
# Make al & py execution and shared library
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
    # Create a temporary directory with all native modules for AL_MODULE_PATH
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
    export AL_MODULE_PATH="$STDLIB_NATIVE_DIR"
    # Stdlib precompilation must fail loudly: a silently skipped module ships
    # a stale (or missing) .alc whose bytecode may not match the fresh
    # binary's opcode table - the mismatch then surfaces as a confusing
    # runtime error instead of a build failure.
    if ! $AL_RUN_ENV "${BUILD_DIR}/lang/al" "$al_file" 2>/dev/null; then
      echo "ERROR: stdlib precompile failed for $module_name" >&2
      exit 1
    fi
    unset AL_MODULE_PATH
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
      echo "ERROR: .alc not found for $module_name after precompile" >&2
      exit 1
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

  # License and notice files travel with the distributed runtime output
  cp "${SCRIPT_PATH}/LICENSE" "${target_dir}/LICENSE"
  cp "${SCRIPT_PATH}/NOTICE" "${target_dir}/NOTICE"
  cp -R "${SCRIPT_PATH}/LICENSES" "${target_dir}/LICENSES"

  # Copy al binary
  cp "${BUILD_DIR}/lang/al" "${target_dir}/bin/al"

  # als language server (docs/design/als.md): bin/als next to ../lib
  if [ -f "${BUILD_DIR}/lang/als" ]; then
    cp "${BUILD_DIR}/lang/als" "${target_dir}/bin/als"
  fi

  # Copy native modules (alphabetical) + libhv dependency
  cp "${BUILD_DIR}/modules/array/libarray${SHARED_LIB_EXT}" "${target_dir}/lib/libarray${SHARED_LIB_EXT}"
  cp "${BUILD_DIR}/modules/codec/libcodec${SHARED_LIB_EXT}" "${target_dir}/lib/libcodec${SHARED_LIB_EXT}"
  cp "${BUILD_DIR}/modules/debug/libdebug${SHARED_LIB_EXT}" "${target_dir}/lib/libdebug${SHARED_LIB_EXT}"
  cp "${BUILD_DIR}/modules/digest/libdigest${SHARED_LIB_EXT}" "${target_dir}/lib/libdigest${SHARED_LIB_EXT}"
  cp "${BUILD_DIR}/modules/fs/libfs${SHARED_LIB_EXT}" "${target_dir}/lib/libfs${SHARED_LIB_EXT}"
  cp "${BUILD_DIR}/modules/http/libhttp${SHARED_LIB_EXT}" "${target_dir}/lib/libhttp${SHARED_LIB_EXT}"
  cp "${BUILD_DIR}/modules/json/libjson${SHARED_LIB_EXT}" "${target_dir}/lib/libjson${SHARED_LIB_EXT}"
  cp "${BUILD_DIR}/modules/math/libmath${SHARED_LIB_EXT}" "${target_dir}/lib/libmath${SHARED_LIB_EXT}"
  cp "${BUILD_DIR}/modules/os/libos${SHARED_LIB_EXT}" "${target_dir}/lib/libos${SHARED_LIB_EXT}"
  cp "${BUILD_DIR}/modules/path/libpath${SHARED_LIB_EXT}" "${target_dir}/lib/libpath${SHARED_LIB_EXT}"
  cp "${BUILD_DIR}/modules/pty/libpty${SHARED_LIB_EXT}" "${target_dir}/lib/libpty${SHARED_LIB_EXT}"
  cp "${BUILD_DIR}/modules/random/librandom${SHARED_LIB_EXT}" "${target_dir}/lib/librandom${SHARED_LIB_EXT}"
  cp "${BUILD_DIR}/modules/re/libre${SHARED_LIB_EXT}" "${target_dir}/lib/libre${SHARED_LIB_EXT}"
  cp "${BUILD_DIR}/modules/signal/libsignal${SHARED_LIB_EXT}" "${target_dir}/lib/libsignal${SHARED_LIB_EXT}"
  cp "${BUILD_DIR}/modules/socket/libsocket${SHARED_LIB_EXT}" "${target_dir}/lib/libsocket${SHARED_LIB_EXT}"
  cp "${BUILD_DIR}/modules/sys/libsys${SHARED_LIB_EXT}" "${target_dir}/lib/libsys${SHARED_LIB_EXT}"
  cp "${BUILD_DIR}/modules/time/libtime${SHARED_LIB_EXT}" "${target_dir}/lib/libtime${SHARED_LIB_EXT}"
  cp "${BUILD_DIR}/modules/uuid/libuuid${SHARED_LIB_EXT}" "${target_dir}/lib/libuuid${SHARED_LIB_EXT}"

  # libhv is built by FetchContent or from http module's libhv-src
  if [ -f "${BUILD_DIR}/lib/libhv${SHARED_LIB_EXT}" ]; then
    cp "${BUILD_DIR}/lib/libhv${SHARED_LIB_EXT}" "${target_dir}/lib/libhv${SHARED_LIB_EXT}"
  elif [ -f "${BUILD_DIR}/modules/http/libhv-src/lib/libhv${SHARED_LIB_EXT}" ]; then
    cp "${BUILD_DIR}/modules/http/libhv-src/lib/libhv${SHARED_LIB_EXT}" "${target_dir}/lib/libhv${SHARED_LIB_EXT}"
  fi

  # =========================================================================
  # Dependency-aware OpenSSL handling (platform-specific)
  #
  # Linux:  Default is verify-only — confirm all shared-lib dependencies of
  #         http.so / hv.so are resolvable at build time.  Set BUNDLE_OPENSSL=1
  #         before building to actually copy the OpenSSL libraries into target/lib
  #         (for deployments on machines where OpenSSL is not guaranteed).
  #
  # macOS:  Always bundle — Homebrew's keg-only OpenSSL is not guaranteed on
  #         target machines.  Use otool to discover the exact dependency names
  #         from the built .dylib files, then copy precisely those files from
  #         the OpenSSL root (derived from CMakeCache) or brew --prefix.
  #
  # Windows: Always bundle — no system-wide package manager guarantee.
  #         (Handled in build.ps1 with Authenticode-based OS-vs-third-party
  #         discrimination; see there for the equivalent logic.)
  # =========================================================================

  # -- Derive OpenSSL root from CMakeCache OPENSSL_INCLUDE_DIR --
  # This is the single source of truth for where CMake found OpenSSL.
  # OPENSSL_INCLUDE_DIR is <root>/include, so one dirname level up is root.
  openssl_root=""
  if [ -f "${BUILD_DIR}/CMakeCache.txt" ]; then
    inc_dir=$(grep "^OPENSSL_INCLUDE_DIR:PATH=" "${BUILD_DIR}/CMakeCache.txt" 2>/dev/null | head -1 | cut -d= -f2-)
    if [ -n "$inc_dir" ]; then
      openssl_root=$(dirname "$inc_dir")
    fi
  fi

  # -----------------------------------------------------------------
  # macOS — always bundle; otool-based precise copy
  # -----------------------------------------------------------------
  if [ "$OS_TYPE" = "macos" ]; then
    openssl_copied=""
    # Collect all non-self imports from http.dylib and hv.dylib via otool
    dylib_deps=$(for dylib in "${target_dir}/lib/libhttp.dylib" "${target_dir}/lib/libhv.dylib" "${target_dir}/lib/libdigest.dylib"; do
      [ -f "$dylib" ] || continue
      otool -L "$dylib" 2>/dev/null | awk 'NR>1{print $1}'
    done | sort -u)

    for dep_path in $dylib_deps; do
      # Skip macOS system libraries/frameworks — always present at runtime,
      # never bundle (they live under /usr/lib and /System/Library).
      case "$dep_path" in
        /usr/lib/*|/System/Library/*) continue ;;
      esac
      dep_name=$(basename "$dep_path")
      [ "$dep_name" = "libhttp.dylib" ] || [ "$dep_name" = "libhv.dylib" ] || [ "$dep_name" = "libdigest.dylib" ] && continue
      # Skip if already present in target
      [ -f "${target_dir}/lib/${dep_name}" ] && continue

      # Locate the real library file (resolve symlinks)
      resolved=""
      # Strategy 1: search under the CMakeCache-derived OpenSSL root
      if [ -n "$openssl_root" ] && [ -d "${openssl_root}/lib" ]; then
        resolved=$(find "${openssl_root}/lib" -maxdepth 1 -name "${dep_name}" -type f 2>/dev/null | head -1)
      fi
      # Strategy 2: ask Homebrew for the OpenSSL prefix
      if [ -z "$resolved" ] && command -v brew &>/dev/null; then
        brew_ssl_prefix=$(brew --prefix openssl 2>/dev/null || true)
        if [ -n "$brew_ssl_prefix" ] && [ -f "${brew_ssl_prefix}/lib/${dep_name}" ]; then
          resolved="${brew_ssl_prefix}/lib/${dep_name}"
        fi
      fi
      # Strategy 3: toolchain sanitizer runtimes. An instrumented build (-A)
      # links libclang_rt.* into the shared modules; the packed layout must
      # carry the runtime or the artifact cannot load on a machine without
      # the Xcode CLT. Resolve through the same compiler CMake used - the
      # exact source the loader reaches via its rpath.
      case "$dep_name" in
        libclang_rt.*)
          cc_bin=$(grep -m1 "^CMAKE_CXX_COMPILER:FILEPATH=" "${BUILD_DIR}/CMakeCache.txt" 2>/dev/null | cut -d= -f2-)
          if [ -z "$cc_bin" ] || [ ! -x "$cc_bin" ]; then
            cc_bin=clang
          fi
          rt_cand=$("$cc_bin" -print-file-name="$dep_name" 2>/dev/null || true)
          if [ -n "$rt_cand" ] && [ "$rt_cand" != "$dep_name" ] && [ -f "$rt_cand" ]; then
            resolved="$rt_cand"
          fi
          ;;
      esac
      # A sanitizer runtime imported by a sanitizer-free build means stale
      # instrumented third-party objects survived a flavor switch: bundling
      # it would ship ASan inside a release artifact. Stop with the cure
      # named instead of emitting an unloadable artifact.
      case "$dep_name" in
        libclang_rt.asan*|libclang_rt.tsan*)
          if [ -z "$ASAN" ] && [ -z "$TSAN" ]; then
            echo "error: '${dep_name}' imported by libhttp/hv in a sanitizer-free build." >&2
            echo "  The build tree holds stale instrumented objects: flavor switches do not rebuild" >&2
            echo "  the hv/http third-party objects. Run a full 'rm -rf build && bash build.sh' to purge." >&2
            exit 1
          fi
          ;;
      esac
      if [ -z "$resolved" ]; then
        echo "  WARNING: macOS dependency '${dep_name}' (imported by libhttp/hv) not found — cannot bundle" >&2
        continue
      fi

      # Sanitizer runtimes bundle into bin/ (next to the executable): every
      # image in the layout carries @executable_path as its FIRST rpath, so
      # the @rpath sanitizer dependency of the binary AND of every module
      # resolves to this one copy - a single runtime instance by
      # construction. Bundling into lib/ instead left the binary and the
      # un-rewritten modules resolving the toolchain original while the
      # rewritten module loaded the lib/ copy, and the second runtime
      # instance self-destructed at init.
      if [[ "$dep_name" == libclang_rt.* ]]; then
        cp -H "$resolved" "${target_dir}/bin/${dep_name}"
      else
        cp -H "$resolved" "${target_dir}/lib/${dep_name}"
      fi
      openssl_copied="${openssl_copied} ${dep_name}"

      # Rewrite the load command in BOTH libhv and libhttp so they use
      # @loader_path (the directory of the loading binary) instead of
      # the original absolute/Homebrew install name. Sanitizer runtimes are
      # NOT rewritten: their @rpath reference resolves through each image's
      # own @executable_path-first rpath to the single bin/ copy above.
      if command -v install_name_tool &>/dev/null; then
        for target_dylib in "${target_dir}/lib/libhv.dylib" "${target_dir}/lib/libhttp.dylib" "${target_dir}/lib/libdigest.dylib"; do
          [ -f "$target_dylib" ] || continue
          case "$dep_name" in
            libclang_rt.*)
              ;;
            *)
              # Only rewrite if the original load command still references the
              # absolute path (no-op if already rewritten in a prior pass).
              # -F: treat dep_path literally (Homebrew paths contain . / @ + etc.)
              if otool -L "$target_dylib" 2>/dev/null | grep -Fq "$dep_path"; then
                install_name_tool -change "$dep_path" "@loader_path/${dep_name}" "$target_dylib" 2>/dev/null || true
              fi
              ;;
          esac
        done
      fi
    done

    if [ -n "$openssl_copied" ]; then
      echo "  (Bundled macOS dependencies:${openssl_copied})"
    fi

  # -----------------------------------------------------------------
  # Linux — verify-only by default; BUNDLE_OPENSSL=1 enables copy
  # -----------------------------------------------------------------
  else
    # Collect transitive .so dependencies of http and hv (excluding self)
    ld_conflict=""
    non_self_deps=$(for so in "${target_dir}/lib/libhttp.so" "${target_dir}/lib/libhv.so" "${target_dir}/lib/libdigest.so"; do
      [ -f "$so" ] || continue
      # Exclude libcrypt.so (legacy libcrypt), NOT libcrypto.so (OpenSSL) —
      # an unanchored /libcrypt/ pattern would wrongly drop libcrypto too.
      ldd "$so" 2>/dev/null | awk '/=>/ && !/ld-linux/ && !/libc\.so/ && !/libm\.so/ && !/libdl\.so/ && !/libpthread\.so/ && !/librt\.so/ && !/libgcc_s/ && !/libstdc\+\+/ && !/linux-vdso/ && !/libresolv/ && !/libnss_/ && !/libcrypt\.so/ {print $1}'
    done | sort -u)

    if [ -z "$non_self_deps" ]; then
      # No non-trivial dependencies — nothing to verify or bundle
      :
    elif [ "${BUNDLE_OPENSSL:-0}" = "1" ]; then
      # -- BUNDLE mode: copy OpenSSL libs using ldconfig (portable, no arch hardcodes) --
      openssl_copied=""
      BUNDLE_LDCONFIG="ldconfig"
      if ! command -v ldconfig >/dev/null 2>&1 && [ -x /sbin/ldconfig ]; then
        BUNDLE_LDCONFIG="/sbin/ldconfig"
      fi
      for dep_name in $non_self_deps; do
        [ -f "${target_dir}/lib/${dep_name}" ] && continue

        # Locate via ldconfig — works on any Linux distro regardless of arch
        resolved=$("$BUNDLE_LDCONFIG" -p 2>/dev/null | awk -v lib="$dep_name" '$0 ~ "^[[:space:]]+" lib "[[:space:]]" {print $NF; exit}')

        # Fallback: CMakeCache root (for locally-built OpenSSL)
        if [ -z "$resolved" ] && [ -n "$openssl_root" ]; then
          for sub in lib lib64; do
            if [ -f "${openssl_root}/${sub}/${dep_name}" ]; then
              resolved="${openssl_root}/${sub}/${dep_name}"
              break
            fi
          done
        fi

        if [ -z "$resolved" ]; then
          ld_conflict="${ld_conflict} ${dep_name}(NOT FOUND)"
          continue
        fi

        # Copy the real file (not symlinks) with the SONAME the loader expects
        cp -L "$resolved" "${target_dir}/lib/${dep_name}"
        openssl_copied="${openssl_copied} ${dep_name}"

        # CRITICAL: patch RPATH on libhv so it can find the bundled .so
        # at $ORIGIN.  RUNPATH is non-transitive on Linux, so libhttp's
        # RPATH does NOT apply to libhv's dependencies — each library needs
        # its own RPATH to resolve its direct imports.
        if [ "$need_patchelf" = "yes" ] && command -v patchelf &>/dev/null; then
          patchelf --set-rpath '$ORIGIN' "${target_dir}/lib/libhv.so" 2>/dev/null || true
        fi
      done

      if [ -n "$openssl_copied" ]; then
        echo "  (Bundled Linux dependencies:${openssl_copied})"
      fi

    else
      # -- Verify-only mode (default): confirm all deps are resolvable --
      # Non-root ssh sessions often lack /sbin in PATH, where bare `ldconfig`
      # resolves to nothing and every dependency reads as unresolvable; fall
      # back to /sbin/ldconfig and finally to the well-known loader paths.
      LDCONFIG_BIN="ldconfig"
      if ! command -v ldconfig >/dev/null 2>&1 && [ -x /sbin/ldconfig ]; then
        LDCONFIG_BIN="/sbin/ldconfig"
      fi
      for dep_name in $non_self_deps; do
        if [ -f "${target_dir}/lib/${dep_name}" ]; then
          continue
        fi
        # Check system search path via ldconfig, then the loader's default dirs
        if "$LDCONFIG_BIN" -p 2>/dev/null | awk -v lib="$dep_name" '$0 ~ "^[[:space:]]+" lib "[[:space:]]" {found=1} END{exit !found}'; then
          continue
        fi
        if [ -f "/usr/lib/${dep_name}" ] || [ -f "/usr/lib64/${dep_name}" ] || [ -f "/lib/${dep_name}" ] ||
          [ -f "/lib64/${dep_name}" ] || [ -f "/usr/local/lib/${dep_name}" ]; then
          continue
        fi
        ld_conflict="${ld_conflict} ${dep_name}"
      done

      if [ -n "$ld_conflict" ]; then
        echo "ERROR: Unresolvable Linux shared-library dependencies:${ld_conflict}" >&2
        echo "       Either install them on the build machine, or re-run with BUNDLE_OPENSSL=1" >&2
        exit 1
      fi
    fi
  fi

  # Fix RPATH / install_name so libhttp finds libhv alongside at runtime
  # (macOS: only the direct libhv reference; macOS OpenSSL rewrites handled above)
  if [ "$need_patchelf" = "yes" ]; then
    if [ "$OS_TYPE" = "macos" ] && command -v install_name_tool &>/dev/null; then
      install_name_tool -change "@rpath/libhv.dylib" "@loader_path/libhv.dylib" "${target_dir}/lib/libhttp${SHARED_LIB_EXT}" 2>/dev/null || true
    elif command -v patchelf &>/dev/null; then
      patchelf --set-rpath '$ORIGIN' "${target_dir}/lib/libhttp${SHARED_LIB_EXT}"
    fi
    # The digest module imports the crypto library the same way http does.
    if command -v patchelf &>/dev/null; then
      patchelf --set-rpath '$ORIGIN' "${target_dir}/lib/libdigest${SHARED_LIB_EXT}" 2>/dev/null || true
    fi
  fi

  # Copy stdlib .alc modules (ALang source-based builtin modules)
  if [ -d "${BUILD_DIR}/stdlib" ]; then
    for alc in "${BUILD_DIR}/stdlib/"*.alc; do
      [ -f "$alc" ] && cp "$alc" "${target_dir}/lib/"
    done
  fi

  # Install the REPL as a stdlib source tree under lib/repl (the flat .alc
  # pipeline covers single-file modules only, and the module resolver prefers
  # .al source over bytecode, so the interpreter boots the REPL from source
  # and per-module caches land in lib/repl/.alc at first use). Local .alc
  # caches from development runs never ship.
  if [ -d "${CURRENT_PATH}/stdlib/repl" ]; then
    rm -rf "${target_dir}/lib/repl"
    cp -R "${CURRENT_PATH}/stdlib/repl" "${target_dir}/lib/repl"
    find "${target_dir}/lib/repl" -name '.alc' -type d -prune -exec rm -rf {} + 2>/dev/null || true
    echo "  ${target_dir}/lib/repl (REPL stdlib module)"
  fi

  # Copy spec with version suffix
  cp "${CURRENT_PATH}/SPEC_zh.md" "${target_dir}/SPEC_zh_${VERSION}.md"
  if [ -f "${CURRENT_PATH}/SPEC_en.md" ]; then
    cp "${CURRENT_PATH}/SPEC_en.md" "${target_dir}/SPEC_en_${VERSION}.md"
  fi

  echo "  ${target_dir}/bin/al"
  echo "  ${target_dir}/SPEC_zh_${VERSION}.md"
}

echo "=============================="
echo "Collecting artifacts..."
echo "=============================="

# Collect to output/
collect_to_dir "${OUTPUT_DIR}" "yes"

# Build fingerprint: record the binary's Mach-O UUID and the producing commit
# into output/build_info.txt - a crash dump records the same UUID, so the
# dump -> commit mapping (and thus exact source correspondence for offline
# symbolization) never depends on which binary happens to be in output/bin.
if [ -f "${OUTPUT_DIR}/bin/al" ] && command -v dwarfdump >/dev/null 2>&1; then
  bin_uuid=$(dwarfdump --uuid "${OUTPUT_DIR}/bin/al" 2>/dev/null | awk 'NR==1{print $2}')
  bin_commit=$(git rev-parse --short=12 HEAD 2>/dev/null || echo unknown)
  if [ -n "$bin_uuid" ]; then
    printf 'uuid=%s\ncommit=%s\n' "$bin_uuid" "$bin_commit" > "${OUTPUT_DIR}/build_info.txt"
    echo "  build_info: uuid=${bin_uuid} commit=${bin_commit}"
  fi
elif [ -f "${OUTPUT_DIR}/bin/al" ] && command -v readelf >/dev/null 2>&1; then
  # Linux fingerprint: the ELF NT_GNU_BUILD_ID note - the same value the
  # crash dump's Linux face reads from the running image (dl_iterate_phdr),
  # so the dump -> build_info mapping holds on Linux too.
  bin_uuid=$(readelf -n "${OUTPUT_DIR}/bin/al" 2>/dev/null | awk '/Build ID/{print tolower($3); exit}')
  bin_commit=$(git rev-parse --short=12 HEAD 2>/dev/null || echo unknown)
  if [ -n "$bin_uuid" ]; then
    printf 'uuid=%s\ncommit=%s\n' "$bin_uuid" "$bin_commit" > "${OUTPUT_DIR}/build_info.txt"
    echo "  build_info: uuid=${bin_uuid} commit=${bin_commit}"
  fi
fi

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
$AL_RUN $LANG_PATH/lang/sample/fibonacci_20.al
case "$RUN_TENSOR" in
    *on*)
        echo "# 2/2: ./al sample/llm_sample.al"
        $AL_RUN $LANG_PATH/lang/sample/llm_sample.al
        ;;
    *)
        echo "# 2/2: sample/llm_sample.al skipped (tensor graph runtime disabled in this build)"
        ;;
esac
echo "=============================="

# Run apy test (opt-in: the Python embedding build, see the -y switch)
case "$ENABLE_PY" in
    *on*)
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
# Detect that up front and either auto-discover a non-signed interpreter on
# PATH or give an actionable error instead of the cryptic dyld "Sanitizer
# load violates platform policy" crash.
if [ -n "$ASAN" ] && [ "$OS_TYPE" = "macos" ]; then
    if codesign -dv "$PYTHON_BIN" 2>&1 | grep -q "Platform identifier"; then
        alt_py=""
        savedIFS="$IFS"
        IFS=":"
        for dir in $PATH; do
            [ -n "$dir" ] && [ -x "$dir/python3" ] || continue
            cand="$dir/python3"
            [ "$cand" = "$PYTHON_BIN" ] && continue
            if ! codesign -dv "$cand" 2>&1 | grep -q "Platform identifier"; then
                alt_py="$cand"
                break
            fi
        done
        IFS="$savedIFS"
        if [ -n "$alt_py" ]; then
            echo "-- ASan: '$PYTHON_BIN' is Apple-signed (DYLD_INSERT_LIBRARIES stripped); using $alt_py for check_api"
            PYTHON_BIN="$alt_py"
        else
            echo "error: ASan build cannot run check_api.py with Apple-signed Python: $PYTHON_BIN" >&2
            echo "  macOS strips DYLD_INSERT_LIBRARIES for Apple-signed interpreters, so the" >&2
            echo "  ASan runtime cannot be preloaded into python." >&2
            echo "  No non-Apple-signed python3 was found on PATH; install one (Homebrew," >&2
            echo "  python.org, or pyenv) or point at it explicitly, e.g.:" >&2
            echo "    PYTHON_BIN=/opt/homebrew/bin/python3 bash build.sh -A" >&2
            echo "  If the CMake cache predates this auto-discovery (it holds the signed" >&2
            echo "  interpreter _py was built against), a full rebuild reconfigures it." >&2
            exit 1
        fi
    fi
fi
$ASAN_ENV $PYTHON_BIN $LANG_PATH/py/python/check_api.py
        ;;
    *)
        echo "py embedding skipped (enable with -y)"
        ;;
esac

echo "=============================="