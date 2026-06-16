# lang subdirectory - inherits settings from root CMakeLists.txt

message("-- CMAKE_CURRENT_SOURCE_DIR: ${CMAKE_CURRENT_SOURCE_DIR}")
message("-- PROJECT_SOURCE_DIR: ${PROJECT_SOURCE_DIR}")

# Build Debug
if("${DEBUG}" STREQUAL "on")
set(CMAKE_BUILD_TYPE "Debug")
else()
set(CMAKE_BUILD_TYPE "Release")
endif()
message("-- CMAKE_BUILD_TYPE: ${CMAKE_BUILD_TYPE}")

set(CMAKE_CXX_FLAGS_DEBUG "$ENV{CXXFLAGS} -O0 -Wall -g2 -ggdb")
set(CMAKE_CXX_FLAGS_RELEASE "$ENV{CXXFLAGS} -O3 -Wall -Werror")
set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -fvisibility=hidden")
# Set PIC option
set(CMAKE_POSITION_INDEPENDENT_CODE ON)  # add_compile_options(-fPIC)

# Include directories - use CMAKE_CURRENT_SOURCE_DIR for lang-specific paths
include_directories(${PROJECT_SOURCE_DIR}/lang)
include_directories(${CMAKE_CURRENT_SOURCE_DIR})
include_directories(${CMAKE_CURRENT_SOURCE_DIR}/c)
include_directories(${CMAKE_CURRENT_SOURCE_DIR}/ir)
include_directories(${CMAKE_CURRENT_SOURCE_DIR}/rt)
include_directories(${CMAKE_CURRENT_SOURCE_DIR}/api)

# Add compiler, ir, and runtime directories
add_subdirectory(c)
add_subdirectory(ir)
add_subdirectory(rt)

set(ALANG_OBJ lexer_obj parser_obj pass_obj compiler_obj vm_obj tensor_obj runtime_obj ops_obj ir_pass_obj emit_obj native_obj dl)

# Create alang execution file
add_executable(al cli/main.cc cli/options.cc)
target_link_libraries(al ${ALANG_OBJ})

# Pass version from build.sh to C++ code
if(DEFINED LANG_VERSION)
  target_compile_definitions(al PRIVATE LANG_VERSION="${LANG_VERSION}")
endif()

# Create shared library. target_compile_options(lang PRIVATE -fPIC)
add_library(lang SHARED api/c_api.cc)
target_link_libraries(lang ${ALANG_OBJ})
