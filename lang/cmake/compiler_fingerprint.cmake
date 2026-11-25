# Recompute the compiler source fingerprint at build time. Invoked as a
# custom-target command (cmake -P) so plain incremental builds, which never
# re-run configure, still refresh the .alc validity seed when the
# bytecode-producing sources change.
#
# The seed must cover every source that shapes emitted bytecode: compiler,
# lexer, parser, ir, and the shared common directory. The vm/runtime/jit/cli
# faces execute bytecode rather than produce it and stay out of the set on
# purpose. The header is rewritten only when the hash moved, so the cache
# sources recompile only then.

set(fp "")
foreach(d IN LISTS FP_DIRS)
  file(GLOB_RECURSE dir_files "${LANG_DIR}/${d}/*")
  list(APPEND fp ${dir_files})
endforeach()
list(SORT fp)
set(content "")
foreach(f ${fp})
  if(IS_DIRECTORY "${f}")
    continue()
  endif()
  file(READ "${f}" chunk)
  string(APPEND content "${chunk}")
endforeach()
string(SHA1 fp "${content}")
set(header "#define ALANG_COMPILER_FINGERPRINT \"${fp}\"\n")
set(old "")
if(EXISTS "${OUT}")
  file(READ "${OUT}" old)
endif()
if(NOT old STREQUAL header)
  file(MAKE_DIRECTORY "${OUT_DIR}")
  file(WRITE "${OUT}" "${header}")
endif()
