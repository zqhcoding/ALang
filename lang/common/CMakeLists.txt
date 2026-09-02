# Unified logging core, shared by all lang targets as an OBJECT library so
# every consumer compiles the same single-instance implementation in.
find_package(Threads REQUIRED)

add_library(common_obj OBJECT logger.cc)

target_link_libraries(common_obj PUBLIC Threads::Threads)

target_include_directories(common_obj PUBLIC ${PROJECT_SOURCE_DIR}/lang)
