# Bytecode cache module
check_debug_log_out()

add_library(cache_obj OBJECT
    bytecode_cache.cc
    bundle_cache.cc
    module_path.cc
)

target_include_directories(cache_obj PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/..
    ${CMAKE_CURRENT_SOURCE_DIR}/../../common
)