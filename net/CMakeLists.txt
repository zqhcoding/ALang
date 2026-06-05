# net subdirectory — builds libnet.so native module
# Pattern follows lang/CMakeLists.txt conventions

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

# Include paths: lang API headers, net/ local headers, libhv headers
include_directories(${PROJECT_SOURCE_DIR}/lang/api)
include_directories(${CMAKE_CURRENT_SOURCE_DIR})
include_directories(${PROJECT_SOURCE_DIR}/deps/libhv/include)

# Optional: enable libhv file logging (via -DENABLE_LIBHV_LOG=ON in cmake args)
option(ENABLE_LIBHV_LOG "Enable libhv file logging (creates libhv.YYYYMMDD.log)" OFF)
if(ENABLE_LIBHV_LOG)
  add_definitions(-DENABLE_LIBHV_LOG)
  message("-- libhv file logging ENABLED for net module")
else()
  message("-- libhv file logging DISABLED for net module (use -DENABLE_LIBHV_LOG=ON to enable)")
endif()

# Collect all .cc sources in net/
file(GLOB_RECURSE NET_SRC_FILES RELATIVE ${CMAKE_CURRENT_SOURCE_DIR} "*.cc")

# Build libnet.so shared library
add_library(net SHARED ${NET_SRC_FILES})

# Find libhv library
find_library(LIBHV_LIBRARY hv
  HINTS ${PROJECT_SOURCE_DIR}/deps/libhv/lib
  NO_DEFAULT_PATH
)
if(NOT LIBHV_LIBRARY)
  message(FATAL_ERROR "libhv not found at ${PROJECT_SOURCE_DIR}/deps/libhv/lib — build it via net/build.sh first")
endif()
message("-- Found libhv: ${LIBHV_LIBRARY}")

# Threading (for std::thread in async DNS)
find_package(Threads REQUIRED)

# Link dependencies
target_link_libraries(net PRIVATE
  ${LIBHV_LIBRARY}
  Threads::Threads
)

# RPATH so libnet.so finds libhv.so at runtime
set_target_properties(net PROPERTIES
  BUILD_RPATH "${PROJECT_SOURCE_DIR}/deps/libhv/lib"
  INSTALL_RPATH "${PROJECT_SOURCE_DIR}/deps/libhv/lib"
)
