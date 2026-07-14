check_debug_log_out()

file(GLOB_RECURSE JIT_SRC_FILES RELATIVE ${CMAKE_CURRENT_SOURCE_DIR} "*.cc")
add_library(jit_obj STATIC ${JIT_SRC_FILES})
target_link_libraries(jit_obj compiler_obj)
