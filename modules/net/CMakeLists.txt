# net subdirectory — builds libnet.so native module
# libhv is fetched and built via CMake FetchContent

message("-- CMAKE_CURRENT_SOURCE_DIR: ${CMAKE_CURRENT_SOURCE_DIR}")

# Build Debug/Release matching parent
if("${DEBUG}" STREQUAL "on")
  set(CMAKE_BUILD_TYPE "Debug")
else()
  set(CMAKE_BUILD_TYPE "Release")
endif()
message("-- CMAKE_BUILD_TYPE: ${CMAKE_BUILD_TYPE}")

set(CMAKE_CXX_FLAGS_DEBUG "$ENV{CXXFLAGS} -O0 -Wall -g2 -ggdb")
set(CMAKE_CXX_FLAGS_RELEASE "$ENV{CXXFLAGS} -O3 -Wall -Werror")
set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -fvisibility=hidden")

check_debug_log_out()

# Include paths: lang API headers, net/ local headers
include_directories(${PROJECT_SOURCE_DIR}/lang/api)
include_directories(${CMAKE_CURRENT_SOURCE_DIR})

# Enable libhv file logging (libhv.YYYYMMDD.log). Default ON via build.sh.
# Use -L OFF to disable at compile time.
# Runtime log level controlled by AL_NET_LOG env var (numeric: 0=VERBOSE, 1=DEBUG, 2=INFO, 6=SILENT).
if(NOT "$ENV{ENABLE_LIBHV_LOG}" STREQUAL "0")
  add_definitions(-DENABLE_LIBHV_LOG)
  message("-- libhv file logging ENABLED (use -L OFF to disable)")
else()
  message("-- libhv file logging DISABLED by -L OFF")
endif()

# Prepare libhv module
set(LIBHV_SRC_PATH "${CMAKE_CURRENT_SOURCE_DIR}/libhv-src")

# Check if libhv already exists in source tree (persistent cache)
if(EXISTS ${LIBHV_SRC_PATH})
    message("-- libhv already exists at ${LIBHV_SRC_PATH}")
    set(BUILD_SHARED_LIBS ON)
    set(WITH_OPENSSL ON)
    add_subdirectory(${LIBHV_SRC_PATH})
    set(LIBHV_BINARY_DIR "${CMAKE_CURRENT_BINARY_DIR}/libhv-src")
else()
    # Download libhv using FetchContent and copy to source tree
    message("-- Downloading libhv module...")
    include(FetchContent)
    set(BUILD_SHARED_LIBS ON)
    FetchContent_Declare(
        libhv
        GIT_REPOSITORY https://github.com/ithewei/libhv.git
        GIT_TAG v1.3.4
        GIT_SHALLOW TRUE
    )
    set(WITH_OPENSSL ON)
    FetchContent_MakeAvailable(libhv)
    message("-- libhv source: ${libhv_SOURCE_DIR}")
    message("-- libhv build:  ${libhv_BINARY_DIR}")

    # Copy downloaded libhv to source tree for persistence
    message("-- Copying ${libhv_SOURCE_DIR} to ${CMAKE_CURRENT_SOURCE_DIR}/...")
    file(COPY ${libhv_SOURCE_DIR} DESTINATION ${CMAKE_CURRENT_SOURCE_DIR})

    set(LIBHV_BINARY_DIR "${libhv_BINARY_DIR}")
endif()

# libhv v1.3.4 uses -Werror which triggers on GCC 12+ for various patterns
# Neutralize -Werror for all libhv targets (we don't control libhv code quality)
foreach(tgt hv hv_static)
  if(TARGET ${tgt})
    target_compile_options(${tgt} PRIVATE -Wno-error)
  endif()
endforeach()

# Collect all .cc sources in net/
file(GLOB_RECURSE NET_SRC_FILES RELATIVE ${CMAKE_CURRENT_SOURCE_DIR} "*.cc")

# Build libnet.so shared library
add_library(net SHARED ${NET_SRC_FILES})

# Threading (for std::thread in async DNS)
find_package(Threads REQUIRED)
find_package(OpenSSL REQUIRED)

# Link dependencies: libhv target + pthread + OpenSSL
target_link_libraries(net PRIVATE
  hv
  Threads::Threads
  OpenSSL::SSL
  OpenSSL::Crypto
)

# RPATH so libnet.so finds libhv.so at runtime
# Use $ORIGIN for relative lookup from output/lib/
set_target_properties(net PROPERTIES
  BUILD_RPATH "${LIBHV_BINARY_DIR}/lib"
  INSTALL_RPATH "\$ORIGIN"
)
