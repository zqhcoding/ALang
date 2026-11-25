# Bytecode cache module

add_library(cache_obj OBJECT
    bytecode_cache.cc
    bundle_cache.cc
    module_path.cc
)

target_include_directories(cache_obj PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/..
    ${CMAKE_CURRENT_SOURCE_DIR}/../../common
)

# The cache build id folds the compiler source fingerprint; make sure the
# generated header exists before this object compiles (build-time refresh,
# see the custom target in lang/CMakeLists.txt).
add_dependencies(cache_obj compiler_fingerprint)