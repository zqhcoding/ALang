#ifndef __FS_CONTEXT_H__
#define __FS_CONTEXT_H__

#include <stdio.h>

typedef struct FsContext {
  FILE *fileHandle;
  char *path;
  char *mode;
  int isOpen;
} FsContext;

FsContext *FsContextNew(const char *path, const char *mode);
void FsContextFree(FsContext *ctx);

#endif  // __FS_CONTEXT_H__