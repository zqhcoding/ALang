#include "fs_adapter.h"
#include "fs_context.h"
#include "blocking_queue.h"
#include "coro_completion.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#include <string>
#include <vector>
#include <cstdint>

// Store FsContext* as LANG_SLOT_INT (pointer casted to long) to avoid
// GcRef corruption — LANG_SLOT_OBJECT would call WrapObject→GcRef on
// the FsContext pointer, corrupting its first 4 bytes (fileHandle).
static FsContext *GetFileCtx(LangModuleApi *api) {
  LangSlot ctxSlot = api->GetAttr(api, api->namespaceObj, "__ctx");
  if (ctxSlot.type != LANG_SLOT_INT) {
    return nullptr;
  }
  return (FsContext *)(uintptr_t)ctxSlot.value.intVal;
}

static void FsInitCoro(LangModuleApi *api) {
  CoroCompletionHub::Instance().Initialize();
  CoroCompletionHub::Instance().RegisterStandalonePumpIfNeeded(api);
}

static LangSlot MakeFileObject(LangModuleApi *api, FsContext *ctx) {
  LangSlot obj = api->MakeObject(api);
  if (obj.type != LANG_SLOT_OBJECT) {
    return api->MakeVoid();
  }

  LangSlot ctxSlot;
  ctxSlot.type = LANG_SLOT_INT;
  ctxSlot.value.intVal = (long)(uintptr_t)ctx;
  api->SetAttr(api, obj.value.objVal, "__ctx", ctxSlot);

  api->RegisterObjectMethod(api, obj.value.objVal, "read", FsFileRead, -1);
  api->RegisterObjectMethod(api, obj.value.objVal, "write", FsFileWrite, 1);
  api->RegisterObjectMethod(api, obj.value.objVal, "close", FsFileClose, 0);
  api->RegisterObjectMethod(api, obj.value.objVal, "seek", FsFileSeek, 2);
  api->RegisterObjectMethod(api, obj.value.objVal, "tell", FsFileTell, 0);
  api->RegisterObjectMethod(api, obj.value.objVal, "readLine", FsFileReadline, 0);
  api->RegisterObjectMethod(api, obj.value.objVal, "readLines", FsFileReadlines, 0);

  return obj;
}

LangSlot FsOpen(LangModuleApi *api, LangSlot *args, int argc) {
  // NOTE: fopen is kept synchronous — it's fast (kernel metadata op) and
  // glibc FILE* handles are tied to the thread that created them.
  // Only read/write operations that may block are async.
  if (argc < 2 || args[0].type != LANG_SLOT_STRING || args[1].type != LANG_SLOT_STRING) {
    return api->MakeVoid();
  }
  const char *path = args[0].value.strVal;
  const char *mode = args[1].value.strVal;

  FILE *fp = fopen(path, mode);
  if (fp == nullptr) {
    return api->MakeVoid();
  }

  FsContext *ctx = FsContextNew(path, mode);
  ctx->fileHandle = fp;
  ctx->isOpen = 1;

  LangSlot obj = MakeFileObject(api, ctx);
  return obj;
}

LangSlot FsFileClose(LangModuleApi *api, LangSlot *args, int argc) {
  FsContext *ctx = GetFileCtx(api);
  if (ctx != nullptr && ctx->isOpen) {
    fclose(ctx->fileHandle);
    ctx->isOpen = 0;
  }
  return api->MakeVoid();
}

LangSlot FsFileRead(LangModuleApi *api, LangSlot *args, int argc) {
  // NOTE: Synchronous — FILE* is thread-local (glibc validates internal state).
  // fread on small reads is fast; only large reads may block briefly.
  // Convert to pread/fd-based async if profiling shows stalls.
  FsContext *ctx = GetFileCtx(api);
  if (ctx == nullptr || !ctx->isOpen) {
    return api->MakeString("");
  }

  if (argc >= 1 && args[0].type == LANG_SLOT_INT) {
    long count = args[0].value.intVal;
    if (count <= 0) {
      return api->MakeString("");
    }
    char *buf = (char *)malloc(static_cast<size_t>(count) + 1);
    if (buf == nullptr) {
      return api->MakeString("");
    }
    size_t nRead = fread(buf, 1, static_cast<size_t>(count), ctx->fileHandle);
    buf[nRead] = '\0';
    LangSlot result = api->MakeString(buf);
    free(buf);
    return result;
  }

  // Read entire remaining content
  if (fseek(ctx->fileHandle, 0, SEEK_END) != 0) {
    return api->MakeString("");
  }
  long fileSize = ftell(ctx->fileHandle);
  if (fileSize <= 0) {
    fseek(ctx->fileHandle, 0, SEEK_SET);
    return api->MakeString("");
  }
  fseek(ctx->fileHandle, 0, SEEK_SET);
  char *buf = (char *)malloc(static_cast<size_t>(fileSize) + 1);
  if (buf == nullptr) {
    return api->MakeString("");
  }
  size_t nRead = fread(buf, 1, static_cast<size_t>(fileSize), ctx->fileHandle);
  buf[nRead] = '\0';
  LangSlot result = api->MakeString(buf);
  free(buf);
  return result;
}

LangSlot FsFileWrite(LangModuleApi *api, LangSlot *args, int argc) {
  // NOTE: Synchronous — FILE* is thread-local, fwrite is buffered and fast.
  FsContext *ctx = GetFileCtx(api);
  if (ctx == nullptr || !ctx->isOpen || argc < 1) {
    return api->MakeInt(0);
  }
  if (args[0].type != LANG_SLOT_STRING) {
    return api->MakeInt(0);
  }
  size_t written = fwrite(args[0].value.strVal, 1, strlen(args[0].value.strVal), ctx->fileHandle);
  return api->MakeInt(static_cast<long>(written));
}

LangSlot FsFileSeek(LangModuleApi *api, LangSlot *args, int argc) {
  // NOTE: Synchronous — seek is fast (kernel metadata op). No async needed.
  FsContext *ctx = GetFileCtx(api);
  if (ctx == nullptr || !ctx->isOpen || argc < 2) {
    return api->MakeInt(-1);
  }
  long offset = 0;
  int whence = SEEK_SET;
  if (args[0].type == LANG_SLOT_INT) {
    offset = args[0].value.intVal;
  }
  if (args[1].type == LANG_SLOT_INT) {
    whence = static_cast<int>(args[1].value.intVal);
  }
  int result = fseek(ctx->fileHandle, offset, whence);
  return api->MakeInt(static_cast<long>(result));
}

LangSlot FsFileTell(LangModuleApi *api, LangSlot *args, int argc) {
  // NOTE: Synchronous — tell is fast. No async needed.
  FsContext *ctx = GetFileCtx(api);
  if (ctx == nullptr || !ctx->isOpen) {
    return api->MakeInt(-1);
  }
  return api->MakeInt(ftell(ctx->fileHandle));
}

LangSlot FsFileReadline(LangModuleApi *api, LangSlot *args, int argc) {
  // NOTE: Synchronous — FILE* is thread-local, fgets is buffered.
  FsContext *ctx = GetFileCtx(api);
  if (ctx == nullptr || !ctx->isOpen) {
    return api->MakeString("");
  }
  char buf[4096];
  if (fgets(buf, sizeof(buf), ctx->fileHandle) == nullptr) {
    return api->MakeString("");
  }
  size_t len = strlen(buf);
  if (len > 0 && buf[len - 1] == '\n') {
    buf[len - 1] = '\0';
  }
  return api->MakeString(buf);
}

LangSlot FsFileReadlines(LangModuleApi *api, LangSlot *args, int argc) {
  // NOTE: Synchronous — FILE* is thread-local, fgets is buffered.
  FsContext *ctx = GetFileCtx(api);
  if (ctx == nullptr || !ctx->isOpen) {
    return api->MakeList(api);
  }
  LangSlot list = api->MakeList(api);
  char buf[4096];
  while (fgets(buf, sizeof(buf), ctx->fileHandle) != nullptr) {
    size_t len = strlen(buf);
    if (len > 0 && buf[len - 1] == '\n') {
      buf[len - 1] = '\0';
    }
    api->ListAppend(api, &list, api->MakeString(buf));
  }
  return list;
}

LangSlot FsReadFile(LangModuleApi *api, LangSlot *args, int argc) {
  // Resume: fread completed, return string
  if (api->resumeContext != nullptr) {
    FsAsyncContext *ctx = (FsAsyncContext *)api->resumeContext;
    if (ctx->errorMsg != nullptr) {
      FsAsyncContextFree(ctx);
      return api->MakeString("");
    }
    LangSlot result;
    if (ctx->content != nullptr) {
      result = api->MakeString(ctx->content);
    } else {
      result = api->MakeString("");
    }
    FsAsyncContextFree(ctx);
    return result;
  }

  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    return api->MakeString("");
  }

  // Not in coroutine context — synchronous fallback
  if (api->heapFrame == nullptr) {
    FILE *fp = fopen(args[0].value.strVal, "rb");
    if (fp == nullptr) {
      return api->MakeString("");
    }
    if (fseek(fp, 0, SEEK_END) != 0) {
      fclose(fp);
      return api->MakeString("");
    }
    long fileSize = ftell(fp);
    if (fileSize <= 0) {
      fclose(fp);
      return api->MakeString("");
    }
    fseek(fp, 0, SEEK_SET);
    char *buf = (char *)malloc(static_cast<size_t>(fileSize) + 1);
    if (buf == nullptr) {
      fclose(fp);
      return api->MakeString("");
    }
    size_t nRead = fread(buf, 1, static_cast<size_t>(fileSize), fp);
    buf[nRead] = '\0';
    fclose(fp);
    LangSlot result = api->MakeString(buf);
    free(buf);
    return result;
  }

  // First call: dispatch readFile to background thread, yield
  FsAsyncContext *actx = FsAsyncContextNew();
  actx->alangCoro = api->heapFrame;
  actx->alangApi = api;
  actx->path = strdup(args[0].value.strVal);

  FsInitCoro(api);

  BlockingWorkQueue::Instance().Submit({
    .func = [](void *c) {
      auto *ac = (FsAsyncContext *)c;
      FILE *fp = fopen(ac->path, "rb");
      if (fp == nullptr) {
        ac->errorMsg = strdup("readFile: cannot open file");
        return;
      }
      if (fseek(fp, 0, SEEK_END) != 0) {
        fclose(fp);
        ac->errorMsg = strdup("readFile: seek failed");
        return;
      }
      long fileSize = ftell(fp);
      if (fileSize <= 0) {
        fclose(fp);
        ac->content = nullptr;
        return;
      }
      fseek(fp, 0, SEEK_SET);
      char *buf = (char *)malloc(static_cast<size_t>(fileSize) + 1);
      if (buf == nullptr) {
        fclose(fp);
        ac->errorMsg = strdup("readFile: malloc failed");
        return;
      }
      size_t nRead = fread(buf, 1, static_cast<size_t>(fileSize), fp);
      buf[nRead] = '\0';
      fclose(fp);
      ac->content = buf;
    },
    .ctx = actx,
    .onComplete = [](void *c) {
      CoroCompletionHub::Instance().PostCompletion(
        [](void *c2) {
          auto *ac = (FsAsyncContext *)c2;
          auto *api = (LangModuleApi *)ac->alangApi;
          api->CoroUnblock(api, ac->alangCoro, ac);
        },
        c);
    },
  });

  api->CoroBlock(api, actx);
  return api->MakeString("");
}

LangSlot FsWriteFile(LangModuleApi *api, LangSlot *args, int argc) {
  // Resume: fwrite completed, return bool
  if (api->resumeContext != nullptr) {
    FsAsyncContext *ctx = (FsAsyncContext *)api->resumeContext;
    if (ctx->errorMsg != nullptr) {
      FsAsyncContextFree(ctx);
      return api->MakeBool(0);
    }
    LangSlot result = api->MakeBool(ctx->resultBool);
    FsAsyncContextFree(ctx);
    return result;
  }

  if (argc < 2 || args[0].type != LANG_SLOT_STRING || args[1].type != LANG_SLOT_STRING) {
    return api->MakeBool(0);
  }

  // Not in coroutine context — synchronous fallback
  if (api->heapFrame == nullptr) {
    FILE *fp = fopen(args[0].value.strVal, "w");
    if (fp == nullptr) {
      return api->MakeBool(0);
    }
    fwrite(args[1].value.strVal, 1, strlen(args[1].value.strVal), fp);
    fclose(fp);
    return api->MakeBool(1);
  }

  // First call: dispatch writeFile to background thread, yield
  FsAsyncContext *actx = FsAsyncContextNew();
  actx->alangCoro = api->heapFrame;
  actx->alangApi = api;
  actx->path = strdup(args[0].value.strVal);
  actx->content = strdup(args[1].value.strVal);
  actx->contentLen = static_cast<long>(strlen(args[1].value.strVal));
  actx->resultBool = 0;

  FsInitCoro(api);

  BlockingWorkQueue::Instance().Submit({
    .func = [](void *c) {
      auto *ac = (FsAsyncContext *)c;
      FILE *fp = fopen(ac->path, "w");
      if (fp == nullptr) {
        ac->errorMsg = strdup("writeFile: cannot open file");
        return;
      }
      fwrite(ac->content, 1, static_cast<size_t>(ac->contentLen), fp);
      fclose(fp);
      ac->resultBool = 1;
    },
    .ctx = actx,
    .onComplete = [](void *c) {
      CoroCompletionHub::Instance().PostCompletion(
        [](void *c2) {
          auto *ac = (FsAsyncContext *)c2;
          auto *api = (LangModuleApi *)ac->alangApi;
          api->CoroUnblock(api, ac->alangCoro, ac);
        },
        c);
    },
  });

  api->CoroBlock(api, actx);
  return api->MakeBool(0);
}

// NOTE: Synchronous — metadata ops are fast (< 1ms). Convert to async if profiling shows stalls.
LangSlot FsExists(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    return api->MakeBool(0);
  }
  struct stat st;
  return api->MakeBool(stat(args[0].value.strVal, &st) == 0);
}

LangSlot FsRemove(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    return api->MakeBool(0);
  }
  return api->MakeBool(remove(args[0].value.strVal) == 0);
}

LangSlot FsRename(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 2 || args[0].type != LANG_SLOT_STRING || args[1].type != LANG_SLOT_STRING) {
    return api->MakeBool(0);
  }
  return api->MakeBool(rename(args[0].value.strVal, args[1].value.strVal) == 0);
}

LangSlot FsCopy(LangModuleApi *api, LangSlot *args, int argc) {
  // Resume: copy completed, return bool
  if (api->resumeContext != nullptr) {
    FsAsyncContext *ctx = (FsAsyncContext *)api->resumeContext;
    if (ctx->errorMsg != nullptr) {
      FsAsyncContextFree(ctx);
      return api->MakeBool(0);
    }
    LangSlot result = api->MakeBool(ctx->resultBool);
    FsAsyncContextFree(ctx);
    return result;
  }

  if (argc < 2 || args[0].type != LANG_SLOT_STRING || args[1].type != LANG_SLOT_STRING) {
    return api->MakeBool(0);
  }

  // Not in coroutine context — synchronous fallback
  if (api->heapFrame == nullptr) {
    FILE *src = fopen(args[0].value.strVal, "rb");
    if (src == nullptr) {
      return api->MakeBool(0);
    }
    FILE *dst = fopen(args[1].value.strVal, "wb");
    if (dst == nullptr) {
      fclose(src);
      return api->MakeBool(0);
    }
    char buf[4096];
    while (true) {
      size_t n = fread(buf, 1, sizeof(buf), src);
      if (n == 0) {
        break;
      }
      fwrite(buf, 1, n, dst);
    }
    fclose(src);
    fclose(dst);
    return api->MakeBool(1);
  }

  // First call: dispatch copy to background thread, yield
  FsAsyncContext *actx = FsAsyncContextNew();
  actx->alangCoro = api->heapFrame;
  actx->alangApi = api;
  actx->path = strdup(args[0].value.strVal);
  actx->destPath = strdup(args[1].value.strVal);
  actx->resultBool = 0;

  FsInitCoro(api);

  BlockingWorkQueue::Instance().Submit({
    .func = [](void *c) {
      auto *ac = (FsAsyncContext *)c;
      FILE *src = fopen(ac->path, "rb");
      if (src == nullptr) {
        ac->errorMsg = strdup("copy: cannot open source file");
        return;
      }
      FILE *dst = fopen(ac->destPath, "wb");
      if (dst == nullptr) {
        fclose(src);
        ac->errorMsg = strdup("copy: cannot open destination file");
        return;
      }
      char buf[4096];
      while (true) {
        size_t n = fread(buf, 1, sizeof(buf), src);
        if (n == 0) {
          break;
        }
        fwrite(buf, 1, n, dst);
      }
      fclose(src);
      fclose(dst);
      ac->resultBool = 1;
    },
    .ctx = actx,
    .onComplete = [](void *c) {
      CoroCompletionHub::Instance().PostCompletion(
        [](void *c2) {
          auto *ac = (FsAsyncContext *)c2;
          auto *api = (LangModuleApi *)ac->alangApi;
          api->CoroUnblock(api, ac->alangCoro, ac);
        },
        c);
    },
  });

  api->CoroBlock(api, actx);
  return api->MakeBool(0);
}

// NOTE: Synchronous — metadata ops are fast (< 1ms).
LangSlot FsMkdir(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    return api->MakeBool(0);
  }
  return api->MakeBool(mkdir(args[0].value.strVal, 0755) == 0);
}

LangSlot FsRmdir(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    return api->MakeBool(0);
  }
  return api->MakeBool(rmdir(args[0].value.strVal) == 0);
}

LangSlot FsListdir(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    return api->MakeList(api);
  }
  DIR *dir = opendir(args[0].value.strVal);
  if (dir == nullptr) {
    return api->MakeList(api);
  }
  LangSlot list = api->MakeList(api);
  struct dirent *entry;
  while ((entry = readdir(dir)) != nullptr) {
    if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) {
      continue;
    }
    api->ListAppend(api, &list, api->MakeString(entry->d_name));
  }
  closedir(dir);
  return list;
}

LangSlot FsIsdir(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    return api->MakeBool(0);
  }
  struct stat st;
  if (stat(args[0].value.strVal, &st) != 0) {
    return api->MakeBool(0);
  }
  return api->MakeBool(S_ISDIR(st.st_mode));
}

LangSlot FsIsfile(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    return api->MakeBool(0);
  }
  struct stat st;
  if (stat(args[0].value.strVal, &st) != 0) {
    return api->MakeBool(0);
  }
  return api->MakeBool(S_ISREG(st.st_mode));
}

LangSlot FsSize(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    return api->MakeInt(0);
  }
  struct stat st;
  if (stat(args[0].value.strVal, &st) != 0) {
    return api->MakeInt(-1);
  }
  return api->MakeInt(static_cast<long>(st.st_size));
}

LangSlot FsCwd(LangModuleApi *api, LangSlot *args, int argc) {
  char buf[4096];
  if (getcwd(buf, sizeof(buf)) == nullptr) {
    return api->MakeString("");
  }
  return api->MakeString(buf);
}
