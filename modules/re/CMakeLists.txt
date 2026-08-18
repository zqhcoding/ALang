# re subdirectory -- builds libre.so native module
# PCRE2 is downloaded and built via CMake FetchContent

message("-- CMAKE_CURRENT_SOURCE_DIR: ${CMAKE_CURRENT_SOURCE_DIR}")

# Build Debug/Release matching parent
if("${DEBUG}" STREQUAL "on")
  set(CMAKE_BUILD_TYPE "Debug")
else()
  set(CMAKE_BUILD_TYPE "Release")
endif()
message("-- CMAKE_BUILD_TYPE: ${CMAKE_BUILD_TYPE}")

if(MSVC)
  set(CMAKE_CXX_FLAGS_DEBUG "$ENV{CXXFLAGS} /Od /W3 /Zi /MDd")
  set(CMAKE_CXX_FLAGS_RELEASE "$ENV{CXXFLAGS} /O2 /W3 /WX /MD")
  set(CMAKE_C_FLAGS_DEBUG "$ENV{CFLAGS} /Od /W3 /Zi /MDd")
  set(CMAKE_C_FLAGS_RELEASE "$ENV{CFLAGS} /O2 /W3 /WX /MD")
else()
  set(CMAKE_CXX_FLAGS_DEBUG "$ENV{CXXFLAGS} -O0 -Wall -g2 -ggdb")
  set(CMAKE_CXX_FLAGS_RELEASE "$ENV{CXXFLAGS} -O3 -Wall -Werror")
  set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -fvisibility=hidden")
endif()

check_debug_log_out()

# Include paths: lang API headers, re/ local headers
include_directories(${PROJECT_SOURCE_DIR}/lang/api)
include_directories(${CMAKE_CURRENT_SOURCE_DIR})
include_directories(${PROJECT_SOURCE_DIR}/modules/common)

# Prepare PCRE2 module
set(PCRE2_SRC_PATH "${CMAKE_CURRENT_SOURCE_DIR}/pcre2-src")

# Check if PCRE2 already exists in source tree (persistent cache)
if(EXISTS ${PCRE2_SRC_PATH})
    message("-- PCRE2 already exists at ${PCRE2_SRC_PATH}")
    set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
    set(PCRE2_BUILD_PCRE2_8 ON CACHE BOOL "" FORCE)
    set(PCRE2_BUILD_PCRE2_16 OFF CACHE BOOL "" FORCE)
    set(PCRE2_BUILD_PCRE2_32 OFF CACHE BOOL "" FORCE)
    set(PCRE2_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(PCRE2_BUILD_PCRE2GREP OFF CACHE BOOL "" FORCE)
    set(PCRE2_SUPPORT_UNICODE ON CACHE BOOL "" FORCE)
    set(PCRE2_STATIC_PIC ON CACHE BOOL "" FORCE)
    if(NOT MSVC)
      set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -fPIC")
    endif()
    set(CMAKE_POLICY_VERSION_MINIMUM 3.5)
    add_subdirectory(${PCRE2_SRC_PATH})
    set(PCRE2_BINARY_DIR "${CMAKE_CURRENT_BINARY_DIR}/pcre2-src")
else()
    # Download PCRE2 using FetchContent and copy to source tree
    message("-- Downloading PCRE2 module...")
    include(FetchContent)
    set(BUILD_SHARED_LIBS OFF)
    set(PCRE2_BUILD_PCRE2_8 ON)
    set(PCRE2_BUILD_PCRE2_16 OFF)
    set(PCRE2_BUILD_PCRE2_32 OFF)
    set(PCRE2_BUILD_TESTS OFF)
    set(PCRE2_BUILD_PCRE2GREP OFF)
    set(PCRE2_SUPPORT_UNICODE ON)
    set(PCRE2_STATIC_PIC ON)
    if(NOT MSVC)
      set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -fPIC")
    endif()
    FetchContent_Declare(
        pcre2
        GIT_REPOSITORY https://github.com/PCRE2Project/pcre2.git
        GIT_TAG pcre2-10.42
        GIT_SHALLOW TRUE
    )
    FetchContent_MakeAvailable(pcre2)
    message("-- PCRE2 source: ${pcre2_SOURCE_DIR}")
    message("-- PCRE2 build:  ${pcre2_BINARY_DIR}")

    # Copy downloaded PCRE2 to source tree for persistence
    message("-- Copying ${pcre2_SOURCE_DIR} to ${CMAKE_CURRENT_SOURCE_DIR}/...")
    file(COPY ${pcre2_SOURCE_DIR} DESTINATION ${CMAKE_CURRENT_SOURCE_DIR})

    set(PCRE2_BINARY_DIR "${pcre2_BINARY_DIR}")
endif()

# Collect all .cc sources in re/
file(GLOB_RECURSE RE_SRC_FILES RELATIVE ${CMAKE_CURRENT_SOURCE_DIR} "*.cc")

# Build libre.so shared library
add_library(re SHARED ${RE_SRC_FILES})

# Link with PCRE2 (static, embedded into libre.so)
target_link_libraries(re PRIVATE pcre2-8)

# RPATH for runtime .so lookup
set_target_properties(re PROPERTIES
  INSTALL_RPATH "\$ORIGIN"
)
