#ifndef __OS_CONTEXT_H__
#define __OS_CONTEXT_H__

typedef struct OsAsyncContext {
  void *langCoro;    // HeapFrame* — coroutine to resume
  void *langApi;     // LangModuleApi* — for CoroUnblock call
  char *cmd;         // strdup'd command string
  char *mode;        // popen mode ("r"/"w")
  long resultInt;    // system() exit code / pclose() status
  char *resultStr;   // popen output (malloc'd, freed on resume)
  int resultStrLen;  // length of resultStr
  char *errorMsg;    // error message (nullptr if no error)
  char *errorType;   // exception class name for typed resume errors (nullptr = RuntimeError)
  int errnoVal;      // errno carried for .errno extension attrs
} OsAsyncContext;

OsAsyncContext *OsAsyncContextNew(void);
void OsAsyncContextFree(OsAsyncContext *ctx);

#endif  // __OS_CONTEXT_H__
