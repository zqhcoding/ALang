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
    # On MSVC, lang.dll re-exports only c_api symbols via dllexport; internal
    # C++ symbols (VM, ops, etc.) are embedded but not exported. To avoid
    # duplicate symbols between lang.dll and the static obj libs, compile
    # c_api.cc directly into _py and link the obj libs (same approach as al).
    #
    # KNOWN LIMITATION: this embeds a second logger instance in _py.pyd
    # alongside the one inside lang.dll (MSVC has no ELF-style symbol
    # interposition, and MSVC data imports require dllimport on every
    # referencing TU, which the shared obj libraries cannot provide). Both
    # instances parse the same AL_LOG_* environment, so default behavior is
    # identical; only AL_LOG_FILE + _py on Windows can show two sink writers
    # for the same file. Unifying requires splitting the obj libs per
    # consumer, which is tracked as a separate build-system task.
    set(_ALANG_OBJ common_obj lexer_obj parser_obj pass_obj compiler_obj vm_obj tensor_obj runtime_obj ops_obj ir_pass_obj native_obj jit_obj)
    target_sources(_py PRIVATE ${PROJECT_SOURCE_DIR}/lang/api/c_api.cc)
    target_link_libraries(_py PRIVATE ${_ALANG_OBJ})
else()
    target_link_libraries(_py PUBLIC lang)
    # lang.so exports the logger core (LANG_LOG_API default visibility), so
    # pybind11_api.cc's LOG_* references resolve against liblang's single
    # logger instance. Do NOT link common_obj here: it would embed a second
    # instance (own env parse, own file sink, own async worker).
endif()