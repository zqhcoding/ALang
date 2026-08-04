# pty subdirectory -- builds the native pty module (libpty)
# POSIX: wraps forkpty() and PTY I/O, depends on -lutil
# Windows: wraps ConPTY (CreatePseudoConsole), requires Windows 10 1809+

message("-- CMAKE_CURRENT_SOURCE_DIR: ${CMAKE_CURRENT_SOURCE_DIR}")

if("${DEBUG}" STREQUAL "on")
  set(CMAKE_BUILD_TYPE "Debug")
else()
  set(CMAKE_BUILD_TYPE "Release")
endif()
message("-- CMAKE_BUILD_TYPE: ${CMAKE_BUILD_TYPE}")

if(MSVC)
  set(CMAKE_CXX_FLAGS_DEBUG "$ENV{CXXFLAGS} /Od /W3 /Zi")
  set(CMAKE_CXX_FLAGS_RELEASE "$ENV{CXXFLAGS} /O2 /W3 /WX")
else()
  set(CMAKE_CXX_FLAGS_DEBUG "$ENV{CXXFLAGS} -O0 -Wall -g2 -ggdb")
  set(CMAKE_CXX_FLAGS_RELEASE "$ENV{CXXFLAGS} -O3 -Wall -Werror")
  set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -fvisibility=hidden")
endif()

check_debug_log_out()

include_directories(${PROJECT_SOURCE_DIR}/lang/api)
include_directories(${CMAKE_CURRENT_SOURCE_DIR})
include_directories(${PROJECT_SOURCE_DIR}/modules/common)

find_package(Threads REQUIRED)

add_library(pty SHARED)
target_link_libraries(pty PRIVATE blocking_common Threads::Threads)
if(WIN32)
  target_sources(pty PRIVATE pty_module.cc pty_adapter_win.cc)
  target_compile_definitions(pty PRIVATE _WIN32_WINNT=0x0A00)
else()
  target_sources(pty PRIVATE pty_module.cc pty_adapter.cc)
  target_link_libraries(pty PRIVATE util)
endif()

set_target_properties(pty PROPERTIES
  INSTALL_RPATH "\$ORIGIN"
)
