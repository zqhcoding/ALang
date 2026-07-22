cmake_minimum_required(VERSION 3.11)

# Set compiler BEFORE project() command to avoid cache rebuild loop
set(CMAKE_C_COMPILER "/usr/bin/gcc")
set(CMAKE_CXX_COMPILER "/usr/bin/g++")

project(alang VERSION 1.0)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(CC gcc)
set(CXX g++)

option(ENABLE_ASAN "Enable AddressSanitizer" OFF)
if(ENABLE_ASAN)
    message("-- AddressSanitizer enabled")
    add_compile_options(-fsanitize=address -fno-omit-frame-pointer -g)
    add_link_options(-fsanitize=address)
endif()

function(check_debug_log_out)
    get_filename_component(CURRENT_FOLDER ${CMAKE_CURRENT_SOURCE_DIR} NAME)
    if("${DEBUG_LOG_OUT_${CURRENT_FOLDER}}" STREQUAL "on")
        message("-- Enable log out for source in ${CMAKE_CURRENT_SOURCE_DIR}")
        add_definitions(-DDEBUG_LOG_OUT)
    endif()
endfunction()


add_subdirectory(${PROJECT_SOURCE_DIR}/lang)
add_subdirectory(${PROJECT_SOURCE_DIR}/py)
add_subdirectory(${PROJECT_SOURCE_DIR}/modules/common)
add_subdirectory(${PROJECT_SOURCE_DIR}/modules/socket)
add_subdirectory(${PROJECT_SOURCE_DIR}/modules/http)
add_subdirectory(${PROJECT_SOURCE_DIR}/modules/re)
add_subdirectory(${PROJECT_SOURCE_DIR}/modules/math)
add_subdirectory(${PROJECT_SOURCE_DIR}/modules/fs)
add_subdirectory(${PROJECT_SOURCE_DIR}/modules/time)
add_subdirectory(${PROJECT_SOURCE_DIR}/modules/os)
add_subdirectory(${PROJECT_SOURCE_DIR}/modules/json)
if(NOT WIN32)
  add_subdirectory(${PROJECT_SOURCE_DIR}/modules/pty)
endif()
add_subdirectory(${PROJECT_SOURCE_DIR}/modules/sys)
add_subdirectory(${PROJECT_SOURCE_DIR}/modules/debug)