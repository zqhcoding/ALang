# json subdirectory -- builds libjson.so native module
# cJSON is downloaded via CMake FetchContent and cached in source tree (same as PCRE2 pattern)
# Locked to cJSON v1.7.18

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

# Prepare cJSON module â€?persistent cache pattern (same as PCRE2/libhv)
set(CJSON_SRC_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cjson-src")

if(EXISTS ${CJSON_SRC_PATH})
    message("-- cJSON already exists at ${CJSON_SRC_PATH}")
else()
    # Download cJSON using FetchContent and copy to source tree for persistence
    message("-- Downloading cJSON module...")
    include(FetchContent)
    FetchContent_Declare(
        cjson
        GIT_REPOSITORY https://github.com/DaveGamble/cJSON.git
        GIT_TAG v1.7.18
        GIT_SHALLOW TRUE
    )
    FetchContent_MakeAvailable(cjson)
    message("-- cJSON source: ${cjson_SOURCE_DIR}")
    message("-- cJSON build:  ${cjson_BINARY_DIR}")

    # Copy downloaded cJSON to source tree for persistence
    message("-- Copying ${cjson_SOURCE_DIR} to ${CMAKE_CURRENT_SOURCE_DIR}/...")
    file(COPY ${cjson_SOURCE_DIR} DESTINATION ${CMAKE_CURRENT_SOURCE_DIR})
endif()

# Collect all .cc sources in json/
file(GLOB_RECURSE JSON_SRC_FILES RELATIVE ${CMAKE_CURRENT_SOURCE_DIR} "*.cc")

# cJSON C source file from the cached directory
set(CJSON_C_FILE "${CJSON_SRC_PATH}/cJSON.c")
include_directories(${CJSON_SRC_PATH})

# Build libjson.so shared library
add_library(json SHARED ${JSON_SRC_FILES} ${CJSON_C_FILE})

set_target_properties(json PROPERTIES
  INSTALL_RPATH "\$ORIGIN"
)