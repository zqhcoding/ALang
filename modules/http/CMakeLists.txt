message("-- CMAKE_CURRENT_SOURCE_DIR: ${CMAKE_CURRENT_SOURCE_DIR}")

if(NOT MSVC)
  if("${DEBUG}" STREQUAL "on")
    set(CMAKE_BUILD_TYPE "Debug")
  else()
    set(CMAKE_BUILD_TYPE "Release")
  endif()
  message("-- CMAKE_BUILD_TYPE: ${CMAKE_BUILD_TYPE}")
endif()

if(MSVC)
  set(CMAKE_CXX_FLAGS_DEBUG "$ENV{CXXFLAGS} /Od /W3 /Zi")
  set(CMAKE_CXX_FLAGS_RELEASE "$ENV{CXXFLAGS} /O2 /W3 /WX")
else()
  set(CMAKE_CXX_FLAGS_DEBUG "$ENV{CXXFLAGS} -O0 -Wall -g2 -ggdb")
  set(CMAKE_CXX_FLAGS_RELEASE "$ENV{CXXFLAGS} -O3 -Wall -Werror")
  set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -fvisibility=hidden")
endif()


include_directories(${PROJECT_SOURCE_DIR}/lang/api)
include_directories(${CMAKE_CURRENT_SOURCE_DIR})
include_directories(${PROJECT_SOURCE_DIR}/modules/common)

if(NOT "$ENV{ENABLE_LIBHV_LOG}" STREQUAL "0")
  add_definitions(-DENABLE_LIBHV_LOG)
  message("-- libhv file logging ENABLED (use -L OFF to disable)")
else()
  message("-- libhv file logging DISABLED by -L OFF")
endif()

set(LIBHV_SRC_PATH "${CMAKE_CURRENT_SOURCE_DIR}/libhv-src")

if(EXISTS ${LIBHV_SRC_PATH})
    message("-- libhv already exists at ${LIBHV_SRC_PATH}")
    set(BUILD_SHARED ON)
    set(BUILD_STATIC OFF)
    set(BUILD_EXAMPLES OFF)
    set(BUILD_SHARED_LIBS ON)
    set(WITH_OPENSSL ON)
    add_subdirectory(${LIBHV_SRC_PATH})
    set(LIBHV_BINARY_DIR "${CMAKE_CURRENT_BINARY_DIR}/libhv-src")
else()
    message("-- Downloading libhv module...")
    include(FetchContent)
    set(BUILD_SHARED ON)
    set(BUILD_STATIC OFF)
    set(BUILD_EXAMPLES OFF)
    set(BUILD_SHARED_LIBS ON)
    FetchContent_Declare(
        libhv
        GIT_REPOSITORY https://github.com/ithewei/libhv.git
        GIT_TAG v1.3.4
        GIT_SHALLOW TRUE
    )
    set(WITH_OPENSSL ON)
    FetchContent_MakeAvailable(libhv)
    message("-- libhv source: ${libhv_SOURCE_DIR}")
    message("-- libhv build:  ${libhv_BINARY_DIR}")

    message("-- Copying ${libhv_SOURCE_DIR} to ${CMAKE_CURRENT_SOURCE_DIR}/...")
    file(COPY ${libhv_SOURCE_DIR} DESTINATION ${CMAKE_CURRENT_SOURCE_DIR})

    set(LIBHV_BINARY_DIR "${libhv_BINARY_DIR}")
endif()

foreach(tgt hv hv_static)
  if(TARGET ${tgt})
    if(MSVC)
      target_compile_options(${tgt} PRIVATE /WX-)
    else()
      target_compile_options(${tgt} PRIVATE -Wno-error)
    endif()
  endif()
endforeach()

set(HTTP_SRC_FILES
  http_adapter.cc
  http_context.cc
  http_hv.cc
  http_module.cc
)

add_library(http SHARED ${HTTP_SRC_FILES})

find_package(Threads REQUIRED)
find_package(OpenSSL REQUIRED)

target_link_libraries(http PRIVATE
  hv
  blocking_common
  Threads::Threads
  OpenSSL::SSL
  OpenSSL::Crypto
)

set_target_properties(http PROPERTIES
  BUILD_RPATH "${LIBHV_BINARY_DIR}/lib;\$ORIGIN"
  INSTALL_RPATH "\$ORIGIN"
)

if(MSVC)
  set_target_properties(http PROPERTIES
    BUILD_RPATH ""
    INSTALL_RPATH ""
  )
endif()
