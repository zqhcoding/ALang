# fs subdirectory -- builds libfs.so native module
# No external dependency needed (wraps POSIX stdio/sys/stat)

message("-- CMAKE_CURRENT_SOURCE_DIR: ${CMAKE_CURRENT_SOURCE_DIR}")

if(NOT MSVC)
  if("${DEBUG}" STREQUAL "on")
    set(CMAKE_BUILD_TYPE "Debug")
  else()
    set(CMAKE_BUILD_TYPE "Release")
  endif()
  message("-- CMAKE_BUILD_TYPE: ${CMAKE_BUILD_TYPE}")
endif()

if(MSVC)
  add_definitions(-D_CRT_SECURE_NO_WARNINGS)
  set(CMAKE_CXX_FLAGS_DEBUG "$ENV{CXXFLAGS} /Od /W3 /Zi /utf-8")
  set(CMAKE_CXX_FLAGS_RELEASE "$ENV{CXXFLAGS} /O2 /W3 /WX /utf-8")
else()
  set(CMAKE_CXX_FLAGS_DEBUG "$ENV{CXXFLAGS} -O0 -Wall -g2 -ggdb")
  set(CMAKE_CXX_FLAGS_RELEASE "$ENV{CXXFLAGS} -O3 -Wall -Werror")
  set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -fvisibility=hidden")
endif()

check_debug_log_out()

include_directories(${PROJECT_SOURCE_DIR}/lang/api)
include_directories(${CMAKE_CURRENT_SOURCE_DIR})
include_directories(${PROJECT_SOURCE_DIR}/modules/common)

file(GLOB_RECURSE FS_SRC_FILES RELATIVE ${CMAKE_CURRENT_SOURCE_DIR} "*.cc")

find_package(Threads REQUIRED)

add_library(fs SHARED ${FS_SRC_FILES})
target_link_libraries(fs PRIVATE blocking_common Threads::Threads)

set_target_properties(fs PROPERTIES
  INSTALL_RPATH "\$ORIGIN"
)