# debug subdirectory -- builds libdebug.so native module
# Interactive debugger with breakpoint, step, next, continue, where, printExpr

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

file(GLOB_RECURSE DEBUG_SRC_FILES RELATIVE ${CMAKE_CURRENT_SOURCE_DIR} "*.cc")

add_library(debug SHARED ${DEBUG_SRC_FILES})

set_target_properties(debug PROPERTIES
  INSTALL_RPATH "\$ORIGIN"
)
