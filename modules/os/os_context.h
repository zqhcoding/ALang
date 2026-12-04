#include <stddef.h>

#ifndef __OS_CONTEXT_H__
#define __OS_CONTEXT_H__

typedef struct OsAsyncContext {
  void *langCoro;       // HeapFrame* — coroutine to resume
  void *langApi;        // LangModuleApi* — for CoroUnblock call
  char *cmd;            // strdup'd command string
  char *mode;           // popen mode ("r"/"w")
  long resultInt;       // system() exit code / pclose() status
  char *resultStr;      // popen output (malloc'd, freed on resume)
  size_t resultStrLen;  // length of resultStr (bytes; payloads may carry NULs)
  char *errorMsg;       // error message (nullptr if no error)
  char *errorType;      // exception class name for typed resume errors (nullptr = RuntimeError)
  int errnoVal;         // errno carried for .errno extension attrs
  int fd;               // spawn handle fd (stdin fd for write, child pid for wait)
  void *handleVal;      // spawn handle value (Windows: stdin write / process HANDLE)
  void *timerHandle;    // coroutine sleep: the event-loop timer wake source (else null)
} OsAsyncContext;

OsAsyncContext *OsAsyncContextNew(void);
void OsAsyncContextFree(OsAsyncContext *ctx);

#endif  // __OS_CONTEXT_H__
