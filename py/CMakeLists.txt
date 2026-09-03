# py subdirectory - inherits settings from root CMakeLists.txt

message("-- CMAKE_CURRENT_SOURCE_DIR: ${CMAKE_CURRENT_SOURCE_DIR}")

if(NOT MSVC)
  if("${DEBUG}" STREQUAL "on")
  set(CMAKE_BUILD_TYPE "Debug")
  else()
  set(CMAKE_BUILD_TYPE "Release")
  endif()
  message("-- CMAKE_BUILD_TYPE: ${CMAKE_BUILD_TYPE}")

  set(CMAKE_CXX_FLAGS_DEBUG "$ENV{CXXFLAGS} -O0 -Wall -g2 -ggdb")
  set(CMAKE_CXX_FLAGS_RELEASE "$ENV{CXXFLAGS} -O3 -Wall")
  set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -fvisibility=hidden")
else()
  set(CMAKE_CXX_FLAGS_DEBUG "$ENV{CXXFLAGS} /Od /W3 /Zi")
  set(CMAKE_CXX_FLAGS_RELEASE "$ENV{CXXFLAGS} /O2 /W3")
endif()


# Include DALang headers - use CMAKE_CURRENT_SOURCE_DIR for relative paths
include_directories(${CMAKE_CURRENT_SOURCE_DIR}/../lang)
include_directories(${CMAKE_CURRENT_SOURCE_DIR}/../lang/c)
include_directories(${CMAKE_CURRENT_SOURCE_DIR}/../lang/ir)
include_directories(${CMAKE_CURRENT_SOURCE_DIR}/../lang/rt)
include_directories(${CMAKE_CURRENT_SOURCE_DIR}/../lang/api)

# Include apy directories
include_directories(${CMAKE_CURRENT_SOURCE_DIR}/lang_py)

# Prepare pybind11 module
set(depname "pybind11")
set(PYBIND11_PATH "${CMAKE_CURRENT_SOURCE_DIR}/${depname}-src")

# Check if pybind11 already exists in source tree
if(EXISTS ${PYBIND11_PATH})
    message("-- pybind11 already exists at ${PYBIND11_PATH}")
    include_directories(${PYBIND11_PATH}/include)
    add_subdirectory(${PYBIND11_PATH})
else()
    # Download pybind11 using FetchContent and copy to source tree
    message("-- Downloading ${depname} module...")
    include(FetchContent)
    FetchContent_Declare(
        ${depname}
        # Change github repo to gitee's: https://github.com/pybind/pybind11 ==> https://gitee.com/mirrors/pybind11
        GIT_REPOSITORY https://gitee.com/mirrors/pybind11.git
        GIT_TAG 58c382a8e3d7081364d2f5c62e7f429f0412743b # stable
    )
    FetchContent_MakeAvailable(${depname})
    message("-- pybind11_SOURCE_DIR: ${${depname}_SOURCE_DIR}")

    # Copy downloaded pybind11 to source tree for persistence
    message("-- Copying ${${depname}_SOURCE_DIR} to ${CMAKE_CURRENT_SOURCE_DIR}/...")
    file(COPY ${${depname}_SOURCE_DIR} DESTINATION ${CMAKE_CURRENT_SOURCE_DIR})

    # Now use the copied version in source tree
    include_directories(${PYBIND11_PATH}/include)
    add_subdirectory(${PYBIND11_PATH})
endif()

# Add pybind11 sub module
pybind11_add_module(_py NO_EXTRAS lang_py/pybind11_api.cc)
if(MSVC)
    # On MSVC, internal C++ symbols (VM, ops, etc.) are embedded into _py from
    # the obj libs (lang.dll does not export them), and c_api.cc is compiled
    # directly into _py (same approach as al).
    #
    # Single logger instance: the logger core is EXPORTED from lang.dll (see
    # lang/common/CMakeLists.txt logger_dll_obj). common_obj must NOT be
    # linked here — that would embed a second instance (own env parse, own
    # file sink, own async worker). The LOG_* references inside pybind11_api.cc
    # and the obj libs are plain extern functions, resolved against lang.dll's
    # import library.
    set(_ALANG_OBJ lexer_obj parser_obj pass_obj compiler_obj vm_obj tensor_obj runtime_obj ops_obj ir_pass_obj native_obj jit_obj)
    target_sources(_py PRIVATE ${PROJECT_SOURCE_DIR}/lang/api/c_api.cc)
    target_link_libraries(_py PRIVATE ${_ALANG_OBJ})
    target_link_libraries(_py PRIVATE lang)
    # _py.pyd now depends on lang.dll at load time; copy it next to the .pyd
    # (Python's DLL loader searches the extension module's own directory).
    add_custom_command(TARGET _py POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:lang> $<TARGET_FILE_DIR:_py>)
else()
    target_link_libraries(_py PUBLIC lang)
    # lang.so exports the logger core (LANG_LOG_API default visibility), so
    # pybind11_api.cc's LOG_* references resolve against liblang's single
    # logger instance. Do NOT link common_obj here: it would embed a second
    # instance (own env parse, own file sink, own async worker).
endif()