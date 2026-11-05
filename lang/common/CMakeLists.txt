# Unified logging core, shared by all lang targets as an OBJECT library so
# every consumer compiles the same single-instance implementation in.
find_package(Threads REQUIRED)

add_library(common_obj OBJECT logger.cc diagnostic.cc)

target_link_libraries(common_obj PUBLIC Threads::Threads)

target_include_directories(common_obj PUBLIC ${PROJECT_SOURCE_DIR}/lang)

if(MSVC)
  # dllexport copy of the logger linked ONLY into lang.dll, so the logging
  # core is exported from the DLL and every other consumer (_py, ...) resolves
  # against that single instance instead of embedding its own. common_obj
  # (plain, statically linked into al.exe and the ut binaries) must NOT also
  # go into lang.dll — that would duplicate the symbols (LNK2005).
  # diagnostic.cc joins logger.cc here for the same single-instance reason:
  # parser/compiler (inside lang.dll) call RaiseFrontendFatal/RecordFrontendDiag,
  # and the common_obj swap below would leave those unresolved on MSVC.
  add_library(logger_dll_obj OBJECT logger.cc diagnostic.cc)
  target_compile_definitions(logger_dll_obj PRIVATE LANG_LOG_BUILDING)
  target_link_libraries(logger_dll_obj PUBLIC Threads::Threads)
  target_include_directories(logger_dll_obj PUBLIC ${PROJECT_SOURCE_DIR}/lang)
endif()
