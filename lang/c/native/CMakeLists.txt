add_library(native_obj STATIC
    ${CMAKE_CURRENT_SOURCE_DIR}/native_class.cc
    ${CMAKE_CURRENT_SOURCE_DIR}/native_class_plugin.cc
    ${CMAKE_CURRENT_SOURCE_DIR}/exception.cc
)
target_include_directories(native_obj PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
