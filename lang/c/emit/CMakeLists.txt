cmake_minimum_required(VERSION 3.11)
project(CEmit VERSION 1.0)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

check_debug_log_out()

include_directories(${PROJECT_SOURCE_DIR}/..)
include_directories(${PROJECT_SOURCE_DIR}/../lexer)
include_directories(${PROJECT_SOURCE_DIR}/../parser)
include_directories(${PROJECT_SOURCE_DIR}/../../common)

add_library(c_runtime STATIC c_runtime.c)
add_library(c_emitter STATIC c_emitter.cc)
target_link_libraries(c_emitter parser common)