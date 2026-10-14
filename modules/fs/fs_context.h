#ifndef __FS_CONTEXT_H__
#define __FS_CONTEXT_H__

#include <stdio.h>
#include <stdint.h>
#include "lang_module.h"

typedef struct FsContext {
  FILE *fileHandle;
  char *path;
  char *mode;
  int isOpen;
  long long position;  // Logical byte position (tracked manually for Windows text mode)
} FsContext;

FsContext *FsContextNew(const char *path, const char *mode);
void FsContextFree(FsContext *ctx);

// Async operation context for CoroBlock pattern
typedef struct FsAsyncContext {
  void *langCoro;  // HeapFrame* -- coroutine to resume
  void *langApi;   // LangModuleApi* -- for CoroUnblock call
  // Operation parameters and results
  char *path;             // strdup'd path (for readFile/writeFile/copy/open)
  char *mode;             // strdup'd mode (for open)
  char *destPath;         // strdup'd destination path (for copy)
  char *content;          // content to write or read result (malloc'd)
  long contentLen;        // content length
  long resultInt;         // integer result (bytes written, exit code)
  int resultBool;         // boolean result (writeFile/copy success)
  char *errorMsg;         // error message (nullptr if no error)
  const char *errorType;  // typed error class name (e.g. "FileNotFoundError"), or nullptr for OSError
  int errnoVal;           // POSIX errno captured when the error occurred (0 if none)
  char *origPath;         // strdup'd user-passed path (for exception .path attribute)
  // File object operation fields
  FsContext *fsCtx;  // existing FsContext (for file object methods)
  long readCount;    // bytes to read (-1 = read all)
  // File object created on resume (for open)
  void *resultObj;  // created Object* on resume (for open)
  // Lifetime bookkeeping (guarded by the registry mutex in fs_context.cc):
  // one reference for the coroutine side (resume handler or exit detach),
  // one for the in-flight work item while it is queued/running.
  int refs;
  bool abandoned;  // exit teardown detached the coroutine side; the worker
                   // must not post the completion / touch langCoro
} FsAsyncContext;

FsAsyncContext *FsAsyncContextNew(void);
// Drop one reference; the context is freed when the last one goes away.
// Every release also unregisters the context from the live registry, so the
// exit sweep can only observe contexts that still hold their coroutine-side
// reference.
void FsAsyncContextFree(FsAsyncContext *ctx);
// Take an extra reference for a work item queued on BlockingWorkQueue.
void FsAsyncContextAcquire(FsAsyncContext *ctx);
// True while the coroutine side is alive (the completion may be posted).
bool FsAsyncContextCoroAlive(FsAsyncContext *ctx);
// Coroutine-side teardown: mark abandoned and drop the coroutine-side
// reference (used by the exit cleanup entry and the shutdown sweep).
void FsAsyncContextReleaseCoroRef(FsAsyncContext *ctx);

// Module-namespace __finalize: free async contexts orphaned by the
// completion-vs-exit race (registered by fs module init).
LangSlot FsAsyncShutdownSweep(LangModuleApi *api, LangSlot *args, int argc);

#endif  // __FS_CONTEXT_H__
