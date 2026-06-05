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

# Optional: enable libhv file logging (via -DENABLE_LIBHV_LOG=ON in cmake args)
option(ENABLE_LIBHV_LOG "Enable libhv file logging (creates libhv.YYYYMMDD.log)" OFF)
if(ENABLE_LIBHV_LOG)
  add_definitions(-DENABLE_LIBHV_LOG)
  message("-- libhv file logging ENABLED for net module")
endif()

# Fetch libhv from GitHub (cached in build/_deps after first download)
include(FetchContent)
set(BUILD_SHARED_LIBS ON)
FetchContent_Declare(
  libhv
  GIT_REPOSITORY https://github.com/ithewei/libhv.git
  GIT_TAG v1.3.4
  GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(libhv)
message("-- libhv source: ${libhv_SOURCE_DIR}")
message("-- libhv build:  ${libhv_BINARY_DIR}")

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

# Link dependencies: libhv target + pthread
target_link_libraries(net PRIVATE
  hv
  Threads::Threads
)

# RPATH so libnet.so finds libhv.so at runtime
# Use $ORIGIN for relative lookup from output/lib/
set_target_properties(net PROPERTIES
  BUILD_RPATH "${libhv_BINARY_DIR}/lib"
  INSTALL_RPATH "\$ORIGIN"
)
