cmake_minimum_required(VERSION 3.11)
project(native_class_plugins C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Root of the alang project (for lang/api/lang_native_class.h)
get_filename_component(ALANG_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/../.. ABSOLUTE)
include_directories(${ALANG_ROOT})

# Counter native class .so — output name must match <ClassName>_<N>.so convention
add_library(native_class_counter MODULE native_class_counter.cc)
set_target_properties(native_class_counter PROPERTIES
    PREFIX ""
    OUTPUT_NAME "Counter_1"
    SUFFIX ".so"
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
)
