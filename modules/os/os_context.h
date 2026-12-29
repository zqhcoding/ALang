#include "posix_compat.h"
#include <stddef.h>

#include <atomic>

#ifndef __OS_CONTEXT_H__
#define __OS_CONTEXT_H__

typedef struct OsAsyncContext {
  void *langCoro{nullptr};      // HeapFrame* — coroutine to resume
  void *langApi{nullptr};       // LangModuleApi* — for the wake call
  char *cmd{nullptr};           // strdup'd command string
  char *mode{nullptr};          // popen mode ("r"/"w")
  long resultInt{0};            // system() exit code / pclose() status
  char *resultStr{nullptr};     // popen output (malloc'd, freed on resume)
  size_t resultStrLen{0};       // length of resultStr (bytes; payloads may carry NULs)
  char *errorMsg{nullptr};      // error message (nullptr if no error)
  char *errorType{nullptr};     // exception class name for typed resume errors (nullptr = RuntimeError)
  int errnoVal{0};              // errno carried for .errno extension attrs
  int fd{-1};                   // spawn handle fd (stdin fd for write, child pid for wait)
  void *handleVal{nullptr};     // spawn handle value (Windows: stdin write / process HANDLE)
  void *shellChild{nullptr};    // heap OsShellChild of a running shell command (os_adapter.cc frees it on resume)
  void *consoleGuard{nullptr};  // heap ConsoleModeGuard spanning a coroutine shell command (Windows)
  std::atomic<void *> timerHandle{nullptr};  // coroutine sleep: the event-loop timer wake source; exchanged on release
} OsAsyncContext;

OsAsyncContext *OsAsyncContextNew(void);
void OsAsyncContextFree(OsAsyncContext *ctx);

#endif  // __OS_CONTEXT_H__
