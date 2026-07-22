# pty subdirectory -- builds libpty.so native module
# Wraps forkpty() and PTY I/O operations, depends on -lutil
# Not supported on Windows (no forkpty equivalent)

if(NOT WIN32)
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

file(GLOB_RECURSE PTY_SRC_FILES RELATIVE ${CMAKE_CURRENT_SOURCE_DIR} "*.cc")

find_package(Threads REQUIRED)

add_library(pty SHARED ${PTY_SRC_FILES})
target_link_libraries(pty PRIVATE blocking_common Threads::Threads)
if(NOT MSVC)
  target_link_libraries(pty PRIVATE util)
endif()

set_target_properties(pty PROPERTIES
  INSTALL_RPATH "\$ORIGIN"
)
endif()
