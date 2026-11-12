
find_package(Threads REQUIRED)

file(GLOB_RECURSE VM_SRC_FILES RELATIVE ${CMAKE_CURRENT_SOURCE_DIR} CONFIGURE_DEPENDS "*.cc")
# Collector-less build: strip the cycle collector and the forensic
# mark-sweep. gc_roots.cc stays: besides GcMarkRoots (only called from the
# guarded scheduler branch) it hosts the kept crash-time forensics (the
# holder census and frame scans the dead-object busts drive). Kept-code call
# sites of stripped symbols are discarded via the kGcCollectorsBuilt gate in
# gc_hooks.h, so nothing links against the stripped definitions.
if(ALANG_NO_COLLECTORS)
    list(FILTER VM_SRC_FILES EXCLUDE REGEX "gc_cycle\\.cc$|gc_full\\.cc$")
endif()
# gc_diag.cc stays in every build: the diagnostic rounds are barrier
# observers, not collectors - audit/snapshot/diff/retainers need no collector
# machinery, and the one collector-dependent op (findCycles) guards its
# trial-deletion call with the kGcCollectorsBuilt gate like the kept rounds.
add_library(vm_obj STATIC ${VM_SRC_FILES})
target_link_libraries(vm_obj compiler_obj Threads::Threads)