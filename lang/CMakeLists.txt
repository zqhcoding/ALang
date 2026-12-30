# lang subdirectory - inherits settings from root CMakeLists.txt

message("-- CMAKE_CURRENT_SOURCE_DIR: ${CMAKE_CURRENT_SOURCE_DIR}")
message("-- PROJECT_SOURCE_DIR: ${PROJECT_SOURCE_DIR}")

if(NOT MSVC)
  if("${DEBUG}" STREQUAL "on")
  set(CMAKE_BUILD_TYPE "Debug")
  else()
  set(CMAKE_BUILD_TYPE "Release")
  endif()
  message("-- CMAKE_BUILD_TYPE: ${CMAKE_BUILD_TYPE}")

  set(CMAKE_CXX_FLAGS_DEBUG "$ENV{CXXFLAGS} -O0 -Wall -g2 -ggdb")
  set(CMAKE_CXX_FLAGS_RELEASE "$ENV{CXXFLAGS} -O3 -Wall -Werror")
  set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -fvisibility=hidden")
  # Link-time optimization: the interpreter's dispatch loops inline their hot
  # instruction handlers (always_inline / single-call-site inlining), which
  # stopped working once the vm split into core/ modules - cross-TU calls in
  # the hot path collapsed every benchmark 3-5x. LTO restores whole-program
  # inlining at link time.
  set(CMAKE_INTERPROCEDURAL_OPTIMIZATION ON)
else()
  set(CMAKE_CXX_FLAGS_DEBUG "$ENV{CXXFLAGS} /Od /W3 /Zi /Zc:preprocessor /DNOMINMAX")
  set(CMAKE_CXX_FLAGS_RELEASE "$ENV{CXXFLAGS} /O2 /W3 /Zc:preprocessor /DNOMINMAX /wd4819 /wd4996 /wd4146 /wd4101 /wd4267 /wd4244 /wd4018 /wd4068")
  set(CMAKE_CXX_STANDARD 20)
endif()

# Set PIC option (needed for shared libs, no-op on MSVC)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

# Include directories - use CMAKE_CURRENT_SOURCE_DIR for lang-specific paths
include_directories(${PROJECT_SOURCE_DIR}/lang)
include_directories(${CMAKE_CURRENT_SOURCE_DIR})
include_directories(${CMAKE_CURRENT_SOURCE_DIR}/c)
include_directories(${CMAKE_CURRENT_SOURCE_DIR}/ir)
include_directories(${CMAKE_CURRENT_SOURCE_DIR}/rt)
include_directories(${CMAKE_CURRENT_SOURCE_DIR}/api)

# Compiler source fingerprint (the .alc validity seed): a content hash of the
# bytecode-producing source set folded into the cache build id. A compiler-side
# behavior change invalidates every existing .alc even when the opcode table
# and the serialized-payload semantics version stand still - without it a
# pre-existing bytecode defect stays masked by stale downstream caches until
# an unrelated opcode-table change forces a rebuild, and the defect's first
# appearance time decouples from its introduction time. The hash recomputes at
# BUILD time via the custom target below: plain incremental builds never
# re-run configure, and CONFIGURE_DEPENDS only re-globs when the file list
# changes, so a configure-time hash would freeze and miss exactly the
# content-edit case it exists for. The target runs on every build and
# rewrites the header only when the hash moved, so the cache sources
# recompile only then. The vm/runtime/jit/cli faces execute bytecode rather
# than produce it and stay out of the set on purpose.
set(ALANG_FINGERPRINT_HEADER "${CMAKE_CURRENT_BINARY_DIR}/generated/compiler_fingerprint.h")
add_custom_target(compiler_fingerprint ALL
  COMMAND ${CMAKE_COMMAND}
          -DLANG_DIR=${CMAKE_CURRENT_SOURCE_DIR}
          -DOUT=${ALANG_FINGERPRINT_HEADER}
          -DOUT_DIR=${CMAKE_CURRENT_BINARY_DIR}/generated
          -DFP_DIRS="c/compiler\;c/lexer\;c/parser\;c/ir\;c/common\;common"
          -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/compiler_fingerprint.cmake
  COMMENT "Refreshing compiler source fingerprint")
include_directories(${CMAKE_CURRENT_BINARY_DIR}/generated)

# Add compiler, ir, runtime, and common directories
add_subdirectory(common)
add_subdirectory(c)
add_subdirectory(ir)
add_subdirectory(rt)

set(ALANG_OBJ common_obj lexer_obj parser_obj pass_obj compiler_obj vm_obj tensor_obj runtime_obj ops_obj ir_pass_obj native_obj jit_obj)
if(NOT WIN32)
  list(APPEND ALANG_OBJ dl)
endif()

# Create al execution file. The strict sandbox policy parser shares the
# vendored cJSON with the language server: policy errors are a fail-closed
# surface, so hand-rolled text scanning is not acceptable there.
add_executable(al cli/main.cc cli/options.cc cli/self_extract.cc cli/pack.cc cli/run_cmd.cc cli/capability_scan.cc cli/verify_cmd.cc cli/sandbox.cc ${PROJECT_SOURCE_DIR}/modules/json/cjson-src/cJSON.c)
if(WIN32)
  target_sources(al PRIVATE cli/sandbox_win.cc)
endif()
target_link_libraries(al ${ALANG_OBJ})
target_include_directories(al PRIVATE ${PROJECT_SOURCE_DIR}/modules/json/cjson-src)
if(MSVC)
  # user32 must stay delay-loaded: the sandbox display grant references the
  # window-station and desktop APIs, and a static user32 import would fail
  # its DllMain inside an AppContainer run (STATUS_DLL_INIT_FAILED) before
  # main starts - the container child never calls them (the launcher holds
  # the grant and is unsandboxed), and delay-loading keeps the import out of
  # the process init for exactly that path.
  target_link_options(al PRIVATE "/DELAYLOAD:user32.dll")
  target_link_libraries(al delayimp)
endif()
if(ALANG_LIBATOMIC)
  target_link_libraries(al ${ALANG_LIBATOMIC})
endif()

# Create als language server: links the same object
# set as al plus the lang/lsp sources (frontend facade, position model,
# JSON-RPC over the vendored cJSON, feature handlers, formatter, stub
# generation). Output goes next to al so bin/als -> ../lib keeps serving
# module lookup for --gen-stubs.
file(GLOB_RECURSE ALS_LSP_SRC_FILES RELATIVE ${CMAKE_CURRENT_SOURCE_DIR} CONFIGURE_DEPENDS "lsp/*.cc")
add_executable(als ${ALS_LSP_SRC_FILES} ${PROJECT_SOURCE_DIR}/modules/json/cjson-src/cJSON.c)
target_link_libraries(als ${ALANG_OBJ})
if(ALANG_LIBATOMIC)
  target_link_libraries(als ${ALANG_LIBATOMIC})
endif()
if(APPLE)
  target_link_libraries(als "-framework CoreServices")
endif()
target_include_directories(als PRIVATE ${PROJECT_SOURCE_DIR}/modules/json/cjson-src)

# MSVC defaults the main thread to a 1MB stack; deeply nested-but-legal code
# would crash in the recursive-descent parser before the AL_PARSE_DEPTH
# depth counter can report a clean error. Raise to 8MB to match
# the typical main-thread stack on macOS/Linux. The depth counter remains the
# real guard -- this only widens the headroom beneath it.
if(MSVC)
  target_link_options(al PRIVATE "/STACK:8388608")
endif()

# Pass version from build.sh to C++ code
if(DEFINED LANG_VERSION)
  target_compile_definitions(al PRIVATE LANG_VERSION="${LANG_VERSION}")
  target_compile_definitions(als PRIVATE LANG_VERSION="${LANG_VERSION}")
endif()

# Create shared library. target_compile_options(lang PRIVATE -fPIC)
add_library(lang SHARED api/c_api.cc)
if(MSVC)
  # lang.dll must EXPORT the logger core: swap the plain common_obj copy for
  # the LANG_LOG_BUILDING object so _py and other DLL consumers resolve their
  # LOG_* references against this single instance.
  set(ALANG_LANG_OBJ ${ALANG_OBJ})
  list(REMOVE_ITEM ALANG_LANG_OBJ common_obj)
  list(APPEND ALANG_LANG_OBJ logger_dll_obj)
  target_link_libraries(lang PRIVATE ${ALANG_LANG_OBJ})
else()
  # PRIVATE on MSVC avoids LNK2005 (duplicate symbols in _py via lang.dll + obj libs);
  # default (PUBLIC) on Linux/macOS so _py transitively inherits ALANG_OBJ and resolves symbols
  # that lang.so doesn't export (hidden visibility).
  target_link_libraries(lang ${ALANG_OBJ})
  if(ALANG_LIBATOMIC)
    # Plain signature (matches the line above; mixing plain and keyword
    # signatures on one target is a CMake error). Plain items propagate to
    # dependents, so _py embeds the same obj libs and inherits the atomic
    # runtime through lang's link interface.
    target_link_libraries(lang ${ALANG_LIBATOMIC})
  endif()
endif()
