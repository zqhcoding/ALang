# emit subdirectory - inherits settings from parent

check_debug_log_out()

include_directories(${CMAKE_CURRENT_SOURCE_DIR}/..)
include_directories(${CMAKE_CURRENT_SOURCE_DIR}/../lexer)
include_directories(${CMAKE_CURRENT_SOURCE_DIR}/../parser)
include_directories(${CMAKE_CURRENT_SOURCE_DIR}/../../common)

add_library(emit_obj STATIC c_emitter.cc)
target_link_libraries(emit_obj parser_obj)