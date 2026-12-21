cmake_minimum_required(VERSION 3.11)

# Set compiler BEFORE project() to avoid cache rebuild loop
# (MSVC doesn't need explicit compiler path — cmake detects it from environment)
# POSIX-only: multi-config generators ignore forced compilers, but a
# single-config Ninja generator on Windows would inherit these POSIX paths
# and fail to find any compiler. UNIX keeps the gcc force, Windows leaves
# compiler detection to the environment (cl via vcvars).
if(UNIX AND NOT MSVC)
  set(CMAKE_C_COMPILER "/usr/bin/gcc")
  set(CMAKE_CXX_COMPILER "/usr/bin/g++")
  set(CC gcc)
  set(CXX g++)
endif()

project(alang VERSION 1.0)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(MSVC)
  # /FS serializes PDB writes when MTT or /MP runs multiple cl processes
  # (Debug/ASan); Release has no PDB and is unaffected.
  add_compile_options(/wd4819 /wd4996 /utf-8 /Zc:preprocessor /DNOMINMAX /std:c++20 /FS)
  add_definitions(-D_CRT_SECURE_NO_WARNINGS -D_USE_MATH_DEFINES -D_CRT_NONSTDC_NO_DEPRECATE)
  set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreadedDLL")
endif()

option(ENABLE_ASAN "Enable AddressSanitizer" OFF)
if(ENABLE_ASAN)
    message("-- AddressSanitizer enabled")
    if(MSVC)
        add_compile_options(/fsanitize=address)
        add_link_options(/fsanitize=address)
    else()
        add_compile_options(-fsanitize=address -fno-omit-frame-pointer -g)
        add_link_options(-fsanitize=address)
    endif()
endif()

# Collector-less build (ALANG_NO_COLLECTORS, build.sh -N): strips the cycle
# collector, the forensic mark-sweep and the root walk from the vm library.
# RC stays the only reclamation path; AL_GC_MODE=cycle|full aborts at
# startup. The compile-time define is the dependency guard: kept code that
# starts including collector internals breaks this build (compile-as-gate).
option(ALANG_NO_COLLECTORS "Build without the cycle/full collectors (pure RC)" OFF)
if(ALANG_NO_COLLECTORS)
    message("-- Collector-less build enabled (ALANG_NO_COLLECTORS)")
    add_compile_definitions(ALANG_NO_COLLECTORS)
endif()

option(ENABLE_TSAN "Enable ThreadSanitizer" OFF)
if(ENABLE_TSAN)
    message("-- ThreadSanitizer enabled")
    if(NOT MSVC AND NOT APPLE)
        add_compile_options(-fsanitize=thread -fno-omit-frame-pointer -g)
        add_link_options(-fsanitize=thread)
    elseif(APPLE)
        # Apple's sanitizers runtime ships TSan, but TSan is x86_64-only there
        # and conflicts with the arm64 default; keep the option honest.
        message(FATAL_ERROR "ThreadSanitizer is not supported on Apple arm64; run it on Linux x86_64")
    else()
        message(FATAL_ERROR "ThreadSanitizer is not supported with MSVC")
    endif()
endif()

# The tensor graph runtime is opt-in (ENABLE_RUN_TENSOR, build.sh -r). Without
# it the executor never links into the binary and the VM refuses graph codes
# with a clean runtime error instead of silently depending on dead code.
# Global define: the VM (lang/c/vm) guards its graph entry points with it too.
if(NOT ENABLE_RUN_TENSOR OR ENABLE_RUN_TENSOR STREQUAL "off")
    add_definitions(-DSKIP_RUN_TENSOR)
endif()

# The Python embedding (apy/pybind11 host module) is opt-in: it is a
# host-side artifact loaded by Python processes, the interpreter itself never
# links Python, and product packaging never consumes it. Default builds skip
# it along with its Python build dependency and the check_api smoke.
option(ENABLE_PY "Build the Python embedding module (_py) and its canaries" OFF)

# 16-byte struct atomics (GcString::subAnchor) emit __atomic_load_16 /
# __atomic_store_16 calls when the toolchain has no inline 16-byte atomic:
# GCC and Clang on x86-64 route them through libatomic, which the link line
# must then carry, or the final LTO link dies on undefined references. MSVC
# uses its own runtime fallback and arm64 targets are native lock-free, so
# both probe clean and keep the link line unchanged. The probe mirrors the
# exact pattern the VM uses (relaxed load + store of a two-word struct).
include(CheckCXXSourceCompiles)
check_cxx_source_compiles("
    #include <atomic>
    #include <cstddef>
    struct S16 { std::size_t a; std::size_t b; };
    int main() {
        std::atomic<S16> v{S16{1, 2}};
        S16 x = v.load(std::memory_order_relaxed);
        v.store(x, std::memory_order_relaxed);
        return 0;
    }" ALANG_HAVE_16B_ATOMIC_INLINE)
set(ALANG_LIBATOMIC "")
if(NOT MSVC AND NOT ALANG_HAVE_16B_ATOMIC_INLINE)
    # Plain linker name: the gcc driver resolves -latomic through its private
    # runtime directory even where the dev symlink is absent from the system
    # lib dirs. A truly missing runtime fails loudly at link time.
    set(ALANG_LIBATOMIC "atomic")
    message("-- Linking libatomic for 16-byte struct atomics")
endif()

add_subdirectory(${PROJECT_SOURCE_DIR}/lang)
if(ENABLE_PY)
    add_subdirectory(${PROJECT_SOURCE_DIR}/py)
endif()
# Native stdlib modules in alphabetical order; `common` is the shared
# static helper the modules link against, so it stays first.
add_subdirectory(${PROJECT_SOURCE_DIR}/modules/common)
add_subdirectory(${PROJECT_SOURCE_DIR}/modules/array)
add_subdirectory(${PROJECT_SOURCE_DIR}/modules/codec)
add_subdirectory(${PROJECT_SOURCE_DIR}/modules/debug)
add_subdirectory(${PROJECT_SOURCE_DIR}/modules/digest)
add_subdirectory(${PROJECT_SOURCE_DIR}/modules/fs)
add_subdirectory(${PROJECT_SOURCE_DIR}/modules/http)
add_subdirectory(${PROJECT_SOURCE_DIR}/modules/json)
add_subdirectory(${PROJECT_SOURCE_DIR}/modules/math)
add_subdirectory(${PROJECT_SOURCE_DIR}/modules/os)
add_subdirectory(${PROJECT_SOURCE_DIR}/modules/path)
add_subdirectory(${PROJECT_SOURCE_DIR}/modules/pty)
add_subdirectory(${PROJECT_SOURCE_DIR}/modules/random)
add_subdirectory(${PROJECT_SOURCE_DIR}/modules/re)
add_subdirectory(${PROJECT_SOURCE_DIR}/modules/signal)
add_subdirectory(${PROJECT_SOURCE_DIR}/modules/socket)
add_subdirectory(${PROJECT_SOURCE_DIR}/modules/sys)
add_subdirectory(${PROJECT_SOURCE_DIR}/modules/time)
add_subdirectory(${PROJECT_SOURCE_DIR}/modules/uuid)