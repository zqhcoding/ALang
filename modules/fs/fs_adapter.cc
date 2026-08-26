#include "fs_adapter.h"
#include "fs_context.h"
#include "blocking_queue.h"
#include "coro_completion.h"
#include "utf8_util.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <cstdint>
#include <filesystem>
#include <system_error>
namespace fs = std::filesystem;

#ifdef _WIN32
#include <windows.h>
#include <direct.h>
#include <io.h>
#include <sys/stat.h>
#define S_ISDIR(m) ((m) & _S_IFDIR)
#define S_ISREG(m) ((m) & _S_IFREG)
using lang::common::U8ToWide;
#else
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#include <pwd.h>
#endif

// Per-call cleanup passed to CoroBlockWithCleanup. VM shutdown invokes this
// for HeapFrames abandoned in CORO_WAITING state, freeing the FsAsyncContext
// that would otherwise leak at process exit.
static void FsCoroContextCleanup(void *ctx) { FsAsyncContextFree(static_cast<FsAsyncContext *>(ctx)); }

static FILE *PlatformFopen(const char *path, const char *mode) {
#ifdef _WIN32
  std::wstring wpath = U8ToWide(path);
  std::wstring wmode = U8ToWide(mode);
  return _wfopen(wpath.c_str(), wmode.c_str());
#else
  return fopen(path, mode);
#endif
}

static int PlatformStat(const char *path, struct stat *st) {
#ifdef _WIN32
  struct _stat wst;
  std::wstring wpath = U8ToWide(path);
  int ret = _wstat(wpath.c_str(), &wst);
  if (ret == 0 && st != nullptr) {
    *st = {};
    st->st_mode = wst.st_mode;
    st->st_size = static_cast<off_t>(wst.st_size);
    st->st_mtime = wst.st_mtime;
  }
  return ret;
#else
  return stat(path, st);
#endif
}

static int PlatformRemove(const char *path) {
#ifdef _WIN32
  std::wstring wpath = U8ToWide(path);
  return _wremove(wpath.c_str());
#else
  return remove(path);
#endif
}

static int PlatformRename(const char *oldpath, const char *newpath) {
#ifdef _WIN32
  std::wstring wold = U8ToWide(oldpath);
  std::wstring wnew = U8ToWide(newpath);
  return _wrename(wold.c_str(), wnew.c_str());
#else
  return rename(oldpath, newpath);
#endif
}

__attribute__((unused)) static int PlatformMkdir(const char *path) {
#ifdef _WIN32
  std::wstring wpath = U8ToWide(path);
  return _wmkdir(wpath.c_str());
#else
  return mkdir(path, 0755);
#endif
}

// Returns file size or -1 on error. Uses 64-bit ftell on all platforms.
static long long PlatformFileSize(FILE *fp) {
#ifdef _WIN32
  return _ftelli64(fp);
#else
  return ftello(fp);
#endif
}

static FsContext *GetFileCtx(LangModuleApi *api) {
  LangSlot ctxSlot = api->GetAttr(api, api->namespaceObj, "__ctx");
  if (ctxSlot.type != LANG_SLOT_PTR) {
    return nullptr;
  }
  return (FsContext *)ctxSlot.value.ptrVal;
}

static LangSlot FsFileFinalize(LangModuleApi *api, LangSlot *args, int argc) {
  LangSlot ctxSlot = api->GetAttr(api, api->namespaceObj, "__ctx");
  if (ctxSlot.type != LANG_SLOT_PTR) {
    return api->MakeVoid();
  }
  FsContext *ctx = (FsContext *)ctxSlot.value.ptrVal;
  if (ctx != nullptr) {
    FsContextFree(ctx);
  }
  return api->MakeVoid();
}

static void FsInitCoro(LangModuleApi *api) { CoroCompletionHub::Instance().Initialize(api); }

static std::string ResolvePath(const char *path) {
  if (path == nullptr) {
    return "";
  }

  std::string result(path);

  // Step 1: Expand ~ and ~user to home directory
  if (!result.empty() && result[0] == '~') {
    size_t slashPos = result.find('/');
#ifdef _WIN32
    size_t altSlash = result.find('\\');
    if (slashPos == std::string::npos || (altSlash != std::string::npos && altSlash < slashPos)) {
      slashPos = altSlash;
    }
#endif
    std::string tildePart = (slashPos == std::string::npos) ? result.substr(1) : result.substr(1, slashPos - 1);

    std::string homeDir;
    if (tildePart.empty()) {
      const char *home = getenv("HOME");
#ifdef _WIN32
      if (home == nullptr) {
        home = getenv("USERPROFILE");
      }
#endif
      if (home != nullptr) {
        homeDir = home;
      }
    } else {
#ifndef _WIN32
      struct passwd pw;
      struct passwd *pwResult = nullptr;
      char buf[16384];
      if (getpwnam_r(tildePart.c_str(), &pw, buf, sizeof(buf), &pwResult) == 0 && pwResult != nullptr) {
        homeDir = pw.pw_dir;
      }
#endif
    }

    if (!homeDir.empty()) {
      result = (slashPos == std::string::npos) ? homeDir : homeDir + result.substr(slashPos);
    }
  }

  // Step 2: Normalize ., .., symlinks, and relative paths
  //
  // On Windows the wide (UTF-16) path is used: std::filesystem::weakly_canonical
  // converts a char path through the system ANSI code page when resolving, and
  // throws std::system_error for characters with no ANSI mapping (e.g. CJK on
  // a GBK-locale machine) even with the error_code overload. Operating on the
  // wide path avoids that conversion entirely. The try/catch is a final guard so
  // no C++ exception can escape the C API boundary regardless of STL behavior.
  std::error_code ec;
#ifdef _WIN32
  fs::path widePath(U8ToWide(result.c_str()));
  try {
    auto normalized = fs::weakly_canonical(widePath, ec);
    if (!ec) {
      std::wstring wnorm = normalized.wstring();
      int len = WideCharToMultiByte(CP_UTF8, 0, wnorm.c_str(), -1, nullptr, 0, nullptr, nullptr);
      if (len > 0) {
        result.resize(static_cast<size_t>(len) - 1);
        WideCharToMultiByte(CP_UTF8, 0, wnorm.c_str(), -1, &result[0], len, nullptr, nullptr);
      }
    }
  } catch (...) {
    // Unmappable/non-normalizable path: fall back to the original input.
  }
#else
  try {
    auto normalized = fs::weakly_canonical(result, ec);
    if (!ec) {
      result = normalized.string();
    }
  } catch (...) {
    // Fall back to the original input if canonicalization throws.
  }
#endif

  return result;
}

static LangSlot MakeFileObject(LangModuleApi *api, FsContext *ctx) {
  LangSlot obj = api->MakeObject(api);
  if (obj.type != LANG_SLOT_OBJECT) {
    return api->MakeVoid();
  }

  LangSlot ctxSlot;
  ctxSlot.type = LANG_SLOT_PTR;
  ctxSlot.value.ptrVal = ctx;
  api->SetAttr(api, obj.value.objVal, "__ctx", ctxSlot);

  api->RegisterObjectMethod(api, obj.value.objVal, "read", FsFileRead, -1);
  api->RegisterObjectMethod(api, obj.value.objVal, "write", FsFileWrite, 1);
  api->RegisterObjectMethod(api, obj.value.objVal, "close", FsFileClose, 0);
  api->RegisterObjectMethod(api, obj.value.objVal, "seek", FsFileSeek, -1);
  api->RegisterObjectMethod(api, obj.value.objVal, "tell", FsFileTell, 0);
  api->RegisterObjectMethod(api, obj.value.objVal, "readLine", FsFileReadline, -1);
  api->RegisterObjectMethod(api, obj.value.objVal, "readLines", FsFileReadlines, -1);
  api->RegisterObjectMethod(api, obj.value.objVal, "flush", FsFileFlush, 0);
  api->RegisterObjectMethod(api, obj.value.objVal, "truncate", FsFileTruncate, -1);
  api->RegisterObjectMethod(api, obj.value.objVal, "fileno", FsFileFileno, 0);
  api->RegisterObjectMethod(api, obj.value.objVal, "__finalize", FsFileFinalize, 0);

  return obj;
}

LangSlot FsOpen(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 2 || args[0].type != LANG_SLOT_STRING || args[1].type != LANG_SLOT_STRING) {
    api->ThrowTypedError(api, "TypeError", "open requires (path: str, mode: str)");
    return api->MakeVoid();
  }
  std::string resolvedPath = ResolvePath(args[0].value.strVal);
  const char *mode = args[1].value.strVal;

  // Validate mode string
  if (mode[0] != 'r' && mode[0] != 'w' && mode[0] != 'a' && mode[0] != 'x') {
    api->ThrowTypedError(api, "ValueError", "open: invalid mode string");
    return api->MakeVoid();
  }

  FILE *fp = PlatformFopen(resolvedPath.c_str(), mode);
  if (fp == nullptr) {
    // Determine error type from errno
    if (errno == ENOENT) {
      api->ThrowTypedError(api, "FileNotFoundError", "open: file not found");
    } else if (errno == EACCES) {
      api->ThrowTypedError(api, "PermissionError", "open: permission denied");
    } else if (errno == EISDIR) {
      api->ThrowTypedError(api, "IsADirectoryError", "open: path is a directory");
    } else if (errno == EEXIST) {
      api->ThrowTypedError(api, "FileExistsError", "open: file already exists (x mode)");
    } else {
      api->ThrowTypedError(api, "OSError", "open: failed to open file");
    }
    return api->MakeVoid();
  }

  FsContext *ctx = FsContextNew(resolvedPath.c_str(), mode);
  if (ctx == nullptr) {
    fclose(fp);
    api->ThrowTypedError(api, "OSError", "open: failed to allocate context");
    return api->MakeVoid();
  }
  ctx->fileHandle = fp;
  ctx->isOpen = 1;

  LangSlot obj = MakeFileObject(api, ctx);
  return obj;
}

LangSlot FsFileClose(LangModuleApi *api, LangSlot *args, int argc) {
  LangSlot ctxSlot = api->GetAttr(api, api->namespaceObj, "__ctx");
  if (ctxSlot.type != LANG_SLOT_PTR) {
    return api->MakeVoid();
  }
  FsContext *ctx = (FsContext *)ctxSlot.value.ptrVal;
  if (ctx != nullptr) {
    FsContextFree(ctx);
    LangSlot nullSlot;
    nullSlot.type = LANG_SLOT_VOID;
    api->SetAttr(api, api->namespaceObj, "__ctx", nullSlot);
  }
  return api->MakeVoid();
}

LangSlot FsFileRead(LangModuleApi *api, LangSlot *args, int argc) {
  // NOTE: Synchronous - FILE* is thread-local (glibc validates internal state).
  // fread on small reads is fast; only large reads may block briefly.
  // Convert to pread/fd-based async if profiling shows stalls.
  FsContext *ctx = GetFileCtx(api);
  if (ctx == nullptr || !ctx->isOpen) {
    return api->MakeString("");
  }

  if (argc >= 1 && args[0].type == LANG_SLOT_INT) {
    int64_t count = args[0].value.intVal;
    if (count <= 0) {
      return api->MakeString("");
    }
    char *buf = (char *)malloc(static_cast<size_t>(count) + 1);
    if (buf == nullptr) {
      return api->MakeString("");
    }
    size_t nRead = fread(buf, 1, static_cast<size_t>(count), ctx->fileHandle);
    buf[nRead] = '\0';
    if (!lang::common::IsValidUtf8(buf, nRead)) {
      free(buf);
      api->ThrowError(api, "file.read: content contains invalid UTF-8 bytes");
      return api->MakeString("");
    }
    LangSlot result = api->MakeString(buf);
    free(buf);
    return result;
  }

  // Read entire remaining content
  if (fseek(ctx->fileHandle, 0, SEEK_END) != 0) {
    return api->MakeString("");
  }
  long long fileSize = PlatformFileSize(ctx->fileHandle);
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
  if (!lang::common::IsValidUtf8(buf, nRead)) {
    free(buf);
    api->ThrowError(api, "file.read: content contains invalid UTF-8 bytes");
    return api->MakeString("");
  }
  LangSlot result = api->MakeString(buf);
  free(buf);
  return result;
}

LangSlot FsFileWrite(LangModuleApi *api, LangSlot *args, int argc) {
  // NOTE: Synchronous - FILE* is thread-local, fwrite is buffered and fast.
  FsContext *ctx = GetFileCtx(api);
  if (ctx == nullptr || !ctx->isOpen || argc < 1) {
    return api->MakeInt(0);
  }
  if (args[0].type != LANG_SLOT_STRING) {
    return api->MakeInt(0);
  }
  size_t dataLen = strlen(args[0].value.strVal);
  size_t written = fwrite(args[0].value.strVal, 1, dataLen, ctx->fileHandle);
  fflush(ctx->fileHandle);
  return api->MakeInt(static_cast<long>(written == dataLen ? written : 0));
}

LangSlot FsFileSeek(LangModuleApi *api, LangSlot *args, int argc) {
  // NOTE: Synchronous - seek is fast (kernel metadata op). No async needed.
  FsContext *ctx = GetFileCtx(api);
  if (ctx == nullptr || !ctx->isOpen || argc < 2) {
    return api->MakeInt(-1);
  }
  int64_t offset = 0;
  int whence = SEEK_SET;
  if (args[0].type == LANG_SLOT_INT) {
    offset = args[0].value.intVal;
  }
  if (args[1].type == LANG_SLOT_INT) {
    whence = static_cast<int>(args[1].value.intVal);
  }
  int result = fseek(ctx->fileHandle, static_cast<long>(offset), whence);
  return api->MakeInt(static_cast<long>(result));
}

LangSlot FsFileTell(LangModuleApi *api, LangSlot *args, int argc) {
  // NOTE: Synchronous - tell is fast. No async needed.
  FsContext *ctx = GetFileCtx(api);
  if (ctx == nullptr || !ctx->isOpen) {
    return api->MakeInt(-1);
  }
  return api->MakeInt(ftell(ctx->fileHandle));
}

LangSlot FsFileReadline(LangModuleApi *api, LangSlot *args, int argc) {
  // NOTE: Synchronous - FILE* is thread-local, fgets is buffered.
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
  // NOTE: Synchronous - FILE* is thread-local, fgets is buffered.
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
  // Resume: fread completed, return string (strict UTF-8 validated)
  if (api->resumeContext != nullptr) {
    FsAsyncContext *ctx = (FsAsyncContext *)api->resumeContext;
    if (ctx->errorMsg != nullptr) {
      FsAsyncContextFree(ctx);
      return api->MakeString("");
    }
    LangSlot result;
    if (ctx->content != nullptr) {
      if (!lang::common::IsValidUtf8(ctx->content, strlen(ctx->content))) {
        FsAsyncContextFree(ctx);
        api->ThrowError(api, "readFile: file contains invalid UTF-8 bytes");
        return api->MakeString("");
      }
      result = api->MakeString(ctx->content);
    } else {
      result = api->MakeString("");
    }
    FsAsyncContextFree(ctx);
    return result;
  }

  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    api->ThrowTypedError(api, "TypeError", "readFile requires a string path");
    return api->MakeString("");
  }

  std::string resolvedPath = ResolvePath(args[0].value.strVal);

  // Not in coroutine context - synchronous fallback
  if (api->heapFrame == nullptr) {
    FILE *fp = PlatformFopen(resolvedPath.c_str(), "rb");
    if (fp == nullptr) {
      if (errno == ENOENT) {
        api->ThrowTypedError(api, "FileNotFoundError", "readFile: file not found");
      } else if (errno == EACCES) {
        api->ThrowTypedError(api, "PermissionError", "readFile: permission denied");
      } else if (errno == EISDIR) {
        api->ThrowTypedError(api, "IsADirectoryError", "readFile: path is a directory");
      } else {
        api->ThrowTypedError(api, "OSError", "readFile: cannot open file");
      }
      return api->MakeString("");
    }
    if (fseek(fp, 0, SEEK_END) != 0) {
      fclose(fp);
      return api->MakeString("");
    }
    long long fileSize = PlatformFileSize(fp);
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
    if (!lang::common::IsValidUtf8(buf, nRead)) {
      free(buf);
      api->ThrowError(api, "readFile: file contains invalid UTF-8 bytes");
      return api->MakeString("");
    }
    LangSlot result = api->MakeString(buf);
    free(buf);
    return result;
  }

  // First call: dispatch readFile to background thread, yield
  FsAsyncContext *actx = FsAsyncContextNew();
  actx->langCoro = api->heapFrame;
  actx->langApi = api;
  actx->path = strdup(resolvedPath.c_str());

  FsInitCoro(api);

  BlockingWorkQueue::Instance().Submit({
    .func =
      [](void *c) {
        auto *ac = (FsAsyncContext *)c;
        FILE *fp = PlatformFopen(ac->path, "rb");
        if (fp == nullptr) {
          ac->errorMsg = strdup("readFile: cannot open file");
          return;
        }
        if (fseek(fp, 0, SEEK_END) != 0) {
          fclose(fp);
          ac->errorMsg = strdup("readFile: seek failed");
          return;
        }
        long long fileSize = PlatformFileSize(fp);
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
    .onComplete =
      [](void *c) {
        CoroCompletionHub::Instance().PostCompletion(
          [](void *c2) {
            auto *ac = (FsAsyncContext *)c2;
            auto *api = (LangModuleApi *)ac->langApi;
            api->CoroUnblock(api, ac->langCoro, ac);
          },
          c);
      },
  });

  api->CoroBlockWithCleanup(api, actx, FsCoroContextCleanup);
  return api->MakeString("");
}

LangSlot FsReadBytes(LangModuleApi *api, LangSlot *args, int argc) {
  // Resume: fread completed, return raw bytes (no decode)
  if (api->resumeContext != nullptr) {
    FsAsyncContext *ctx = (FsAsyncContext *)api->resumeContext;
    if (ctx->errorMsg != nullptr) {
      FsAsyncContextFree(ctx);
      return api->MakeString("");
    }
    LangSlot result;
    if (ctx->content != nullptr) {
      result = api->MakeBytes(api, ctx->content, static_cast<size_t>(ctx->contentLen));
    } else {
      result = api->MakeBytes(api, "", 0);
    }
    FsAsyncContextFree(ctx);
    return result;
  }

  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    return api->MakeBytes(api, "", 0);
  }

  std::string resolvedPath = ResolvePath(args[0].value.strVal);

  // Not in coroutine context - synchronous fallback
  if (api->heapFrame == nullptr) {
    FILE *fp = PlatformFopen(resolvedPath.c_str(), "rb");
    if (fp == nullptr) {
      return api->MakeBytes(api, "", 0);
    }
    if (fseek(fp, 0, SEEK_END) != 0) {
      fclose(fp);
      return api->MakeBytes(api, "", 0);
    }
    long long fileSize = PlatformFileSize(fp);
    if (fileSize <= 0) {
      fclose(fp);
      return api->MakeBytes(api, "", 0);
    }
    fseek(fp, 0, SEEK_SET);
    char *buf = (char *)malloc(static_cast<size_t>(fileSize));
    if (buf == nullptr) {
      fclose(fp);
      return api->MakeBytes(api, "", 0);
    }
    size_t nRead = fread(buf, 1, static_cast<size_t>(fileSize), fp);
    fclose(fp);
    LangSlot result = api->MakeBytes(api, buf, nRead);
    free(buf);
    return result;
  }

  // First call: dispatch readBytes to background thread, yield
  FsAsyncContext *actx = FsAsyncContextNew();
  actx->langCoro = api->heapFrame;
  actx->langApi = api;
  actx->path = strdup(resolvedPath.c_str());

  FsInitCoro(api);

  BlockingWorkQueue::Instance().Submit({
    .func =
      [](void *c) {
        auto *ac = (FsAsyncContext *)c;
        FILE *fp = PlatformFopen(ac->path, "rb");
        if (fp == nullptr) {
          ac->errorMsg = strdup("readBytes: cannot open file");
          return;
        }
        if (fseek(fp, 0, SEEK_END) != 0) {
          fclose(fp);
          ac->errorMsg = strdup("readBytes: seek failed");
          return;
        }
        long long fileSize = PlatformFileSize(fp);
        if (fileSize <= 0) {
          fclose(fp);
          ac->content = nullptr;
          return;
        }
        fseek(fp, 0, SEEK_SET);
        char *buf = (char *)malloc(static_cast<size_t>(fileSize));
        if (buf == nullptr) {
          fclose(fp);
          ac->errorMsg = strdup("readBytes: malloc failed");
          return;
        }
        size_t nRead = fread(buf, 1, static_cast<size_t>(fileSize), fp);
        fclose(fp);
        ac->content = buf;
        ac->contentLen = static_cast<long>(nRead);
      },
    .ctx = actx,
    .onComplete =
      [](void *c) {
        CoroCompletionHub::Instance().PostCompletion(
          [](void *c2) {
            auto *ac = (FsAsyncContext *)c2;
            auto *api = (LangModuleApi *)ac->langApi;
            api->CoroUnblock(api, ac->langCoro, ac);
          },
          c);
      },
  });

  api->CoroBlockWithCleanup(api, actx, FsCoroContextCleanup);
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

  std::string resolvedPath = ResolvePath(args[0].value.strVal);

  // Not in coroutine context - synchronous fallback
  if (api->heapFrame == nullptr) {
    FILE *fp = PlatformFopen(resolvedPath.c_str(), "w");
    if (fp == nullptr) {
      return api->MakeBool(0);
    }
    size_t dataLen = strlen(args[1].value.strVal);
    size_t written = fwrite(args[1].value.strVal, 1, dataLen, fp);
    fclose(fp);
    return api->MakeBool(written == dataLen ? 1 : 0);
  }

  // First call: dispatch writeFile to background thread, yield
  FsAsyncContext *actx = FsAsyncContextNew();
  actx->langCoro = api->heapFrame;
  actx->langApi = api;
  actx->path = strdup(resolvedPath.c_str());
  actx->content = strdup(args[1].value.strVal);
  actx->contentLen = static_cast<long>(strlen(args[1].value.strVal));
  actx->resultBool = 0;

  FsInitCoro(api);

  BlockingWorkQueue::Instance().Submit({
    .func =
      [](void *c) {
        auto *ac = (FsAsyncContext *)c;
        FILE *fp = PlatformFopen(ac->path, "w");
        if (fp == nullptr) {
          ac->errorMsg = strdup("writeFile: cannot open file");
          return;
        }
        size_t written = fwrite(ac->content, 1, static_cast<size_t>(ac->contentLen), fp);
        fclose(fp);
        ac->resultBool = (written == static_cast<size_t>(ac->contentLen)) ? 1 : 0;
      },
    .ctx = actx,
    .onComplete =
      [](void *c) {
        CoroCompletionHub::Instance().PostCompletion(
          [](void *c2) {
            auto *ac = (FsAsyncContext *)c2;
            auto *api = (LangModuleApi *)ac->langApi;
            api->CoroUnblock(api, ac->langCoro, ac);
          },
          c);
      },
  });

  api->CoroBlockWithCleanup(api, actx, FsCoroContextCleanup);
  return api->MakeBool(0);
}

// NOTE: Synchronous - metadata ops are fast (< 1ms). Convert to async if profiling shows stalls.
LangSlot FsExists(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    return api->MakeBool(0);
  }
  std::string resolvedPath = ResolvePath(args[0].value.strVal);
  struct stat st;
  return api->MakeBool(PlatformStat(resolvedPath.c_str(), &st) == 0);
}

LangSlot FsRemove(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    return api->MakeBool(0);
  }
  std::string resolvedPath = ResolvePath(args[0].value.strVal);
  return api->MakeBool(PlatformRemove(resolvedPath.c_str()) == 0);
}

LangSlot FsRename(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 2 || args[0].type != LANG_SLOT_STRING || args[1].type != LANG_SLOT_STRING) {
    return api->MakeBool(0);
  }
  std::string resolvedOld = ResolvePath(args[0].value.strVal);
  std::string resolvedNew = ResolvePath(args[1].value.strVal);
  return api->MakeBool(PlatformRename(resolvedOld.c_str(), resolvedNew.c_str()) == 0);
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

  std::string resolvedSrc = ResolvePath(args[0].value.strVal);
  std::string resolvedDst = ResolvePath(args[1].value.strVal);

  // Not in coroutine context - synchronous fallback
  if (api->heapFrame == nullptr) {
    FILE *src = PlatformFopen(resolvedSrc.c_str(), "rb");
    if (src == nullptr) {
      return api->MakeBool(0);
    }
    FILE *dst = PlatformFopen(resolvedDst.c_str(), "wb");
    if (dst == nullptr) {
      fclose(src);
      return api->MakeBool(0);
    }
    bool ok = true;
    char buf[4096];
    while (true) {
      size_t n = fread(buf, 1, sizeof(buf), src);
      if (n == 0) {
        if (ferror(src)) {
          ok = false;
        }
        break;
      }
      if (fwrite(buf, 1, n, dst) != n) {
        ok = false;
        break;
      }
    }
    fclose(src);
    fclose(dst);
    return api->MakeBool(ok ? 1 : 0);
  }

  // First call: dispatch copy to background thread, yield
  FsAsyncContext *actx = FsAsyncContextNew();
  actx->langCoro = api->heapFrame;
  actx->langApi = api;
  actx->path = strdup(resolvedSrc.c_str());
  actx->destPath = strdup(resolvedDst.c_str());
  actx->resultBool = 0;

  FsInitCoro(api);

  BlockingWorkQueue::Instance().Submit({
    .func =
      [](void *c) {
        auto *ac = (FsAsyncContext *)c;
        FILE *src = PlatformFopen(ac->path, "rb");
        if (src == nullptr) {
          ac->errorMsg = strdup("copy: cannot open source file");
          return;
        }
        FILE *dst = PlatformFopen(ac->destPath, "wb");
        if (dst == nullptr) {
          fclose(src);
          ac->errorMsg = strdup("copy: cannot open destination file");
          return;
        }
        bool ok = true;
        char buf[4096];
        while (true) {
          size_t n = fread(buf, 1, sizeof(buf), src);
          if (n == 0) {
            if (ferror(src)) {
              ok = false;
            }
            break;
          }
          if (fwrite(buf, 1, n, dst) != n) {
            ok = false;
            break;
          }
        }
        fclose(src);
        fclose(dst);
        ac->resultBool = ok ? 1 : 0;
      },
    .ctx = actx,
    .onComplete =
      [](void *c) {
        CoroCompletionHub::Instance().PostCompletion(
          [](void *c2) {
            auto *ac = (FsAsyncContext *)c2;
            auto *api = (LangModuleApi *)ac->langApi;
            api->CoroUnblock(api, ac->langCoro, ac);
          },
          c);
      },
  });

  api->CoroBlockWithCleanup(api, actx, FsCoroContextCleanup);
  return api->MakeBool(0);
}

// NOTE: Synchronous - metadata ops are fast (< 1ms).
LangSlot FsMkdir(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    api->ThrowTypedError(api, "TypeError", "mkDir requires a string path");
    return api->MakeVoid();
  }
  std::string resolvedPath = ResolvePath(args[0].value.strVal);
  bool recursive = false;
  bool existOk = false;
  if (argc >= 2 && args[1].type == LANG_SLOT_BOOL) {
    recursive = args[1].value.boolVal;
  }
  if (argc >= 3 && args[2].type == LANG_SLOT_BOOL) {
    existOk = args[2].value.boolVal;
  }
  std::error_code ec;
  if (recursive) {
    std::filesystem::create_directories(resolvedPath, ec);
  } else {
    std::filesystem::create_directory(resolvedPath, ec);
  }
  if (ec) {
    if (ec == std::errc::file_exists && existOk) {
      // OK — directory already exists and existOk=true
    } else if (ec == std::errc::file_exists) {
      api->ThrowTypedError(api, "FileExistsError", "mkDir: directory already exists");
      return api->MakeVoid();
    } else if (ec == std::errc::no_such_file_or_directory) {
      api->ThrowTypedError(api, "FileNotFoundError", "mkDir: parent directory does not exist");
      return api->MakeVoid();
    } else {
      api->ThrowTypedError(api, "OSError", "mkDir: failed to create directory");
      return api->MakeVoid();
    }
  }
  return api->MakeVoid();
}

LangSlot FsRmdir(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    api->ThrowTypedError(api, "TypeError", "removeDir requires a string path");
    return api->MakeVoid();
  }
  std::string resolvedPath = ResolvePath(args[0].value.strVal);
#ifdef _WIN32
  std::wstring wpath = U8ToWide(resolvedPath.c_str());
  int rmResult = _wrmdir(wpath.c_str());
#else
  int rmResult = rmdir(resolvedPath.c_str());
#endif
  if (rmResult != 0) {
    if (errno == ENOENT) {
      api->ThrowTypedError(api, "FileNotFoundError", "removeDir: directory does not exist");
    } else if (errno == ENOTEMPTY || errno == EEXIST) {
      api->ThrowTypedError(api, "OSError", "removeDir: directory not empty");
    } else if (errno == ENOTDIR) {
      api->ThrowTypedError(api, "NotADirectoryError", "removeDir: path is not a directory");
    } else {
      api->ThrowTypedError(api, "OSError", "removeDir: failed to remove directory");
    }
    return api->MakeVoid();
  }
  return api->MakeVoid();
}

LangSlot FsListdir(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    return api->MakeList(api);
  }
  std::string resolvedPath = ResolvePath(args[0].value.strVal);
  LangSlot list = api->MakeList(api);
#ifdef _WIN32
  // Build the search pattern from the UTF-8 path via the wide API. Constructing
  // std::filesystem::path from a const char* would interpret it as ANSI codepage
  // on Windows, so convert with U8ToWide first.
  std::wstring wpath = U8ToWide(resolvedPath.c_str());
  std::wstring searchPath = (std::filesystem::path(wpath) / L"*").wstring();
  WIN32_FIND_DATAW findData;
  HANDLE hFind = FindFirstFileW(searchPath.c_str(), &findData);
  if (hFind == INVALID_HANDLE_VALUE) {
    return list;
  }
  do {
    if (wcscmp(findData.cFileName, L".") == 0 || wcscmp(findData.cFileName, L"..") == 0) {
      continue;
    }
    // A wide file name can expand up to 4x when encoded as UTF-8 (e.g. CJK
    // glyphs). Use a dynamic buffer sized for the worst case. Both the sizing
    // call and the conversion count the terminating null, so a successful
    // conversion returns len == bufLen; 0 signals failure.
    int bufLen = WideCharToMultiByte(CP_UTF8, 0, findData.cFileName, -1, nullptr, 0, nullptr, nullptr);
    if (bufLen > 0) {
      std::string name(static_cast<size_t>(bufLen) - 1, '\0');
      int len = WideCharToMultiByte(CP_UTF8, 0, findData.cFileName, -1, &name[0], bufLen, nullptr, nullptr);
      if (len > 0) {
        api->ListAppend(api, &list, api->MakeString(name.c_str()));
      }
    }
  } while (FindNextFileW(hFind, &findData));
  FindClose(hFind);
#else
  DIR *dir = opendir(resolvedPath.c_str());
  if (dir == nullptr) {
    return list;
  }
  struct dirent *entry;
  while ((entry = readdir(dir)) != nullptr) {
    if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) {
      continue;
    }
    api->ListAppend(api, &list, api->MakeString(entry->d_name));
  }
  closedir(dir);
#endif
  return list;
}

LangSlot FsIsdir(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    return api->MakeBool(0);
  }
  std::string resolvedPath = ResolvePath(args[0].value.strVal);
  struct stat st;
  if (PlatformStat(resolvedPath.c_str(), &st) != 0) {
    return api->MakeBool(0);
  }
  return api->MakeBool(S_ISDIR(st.st_mode));
}

LangSlot FsIsfile(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    return api->MakeBool(0);
  }
  std::string resolvedPath = ResolvePath(args[0].value.strVal);
  struct stat st;
  if (PlatformStat(resolvedPath.c_str(), &st) != 0) {
    return api->MakeBool(0);
  }
  return api->MakeBool(S_ISREG(st.st_mode));
}

LangSlot FsSize(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    return api->MakeInt(0);
  }
  std::string resolvedPath = ResolvePath(args[0].value.strVal);
  struct stat st;
  if (PlatformStat(resolvedPath.c_str(), &st) != 0) {
    return api->MakeInt(-1);
  }
  return api->MakeInt(static_cast<long>(st.st_size));
}

LangSlot FsRealpath(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    api->ThrowError(api, "realpath requires a string argument");
    return api->MakeVoid();
  }
  std::string resolved = ResolvePath(args[0].value.strVal);
  return api->MakeString(resolved.c_str());
}

// ========== New function implementations ==========

LangSlot FsWriteBytes(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 2 || args[0].type != LANG_SLOT_STRING) {
    api->ThrowTypedError(api, "TypeError", "writeBytes requires (path: str, data: bytes)");
    return api->MakeVoid();
  }
  std::string resolvedPath = ResolvePath(args[0].value.strVal);
  FILE *fp = PlatformFopen(resolvedPath.c_str(), "wb");
  if (fp == nullptr) {
    api->ThrowTypedError(api, "OSError", "writeBytes: cannot open file for writing");
    return api->MakeVoid();
  }
  const char *data = nullptr;
  size_t dataLen = 0;
  if (args[1].type == LANG_SLOT_BYTES) {
    data = ((LangBytesBuffer *)args[1].value.ptrVal)->data;
    dataLen = ((LangBytesBuffer *)args[1].value.ptrVal)->len;
  } else if (args[1].type == LANG_SLOT_STRING) {
    data = args[1].value.strVal;
    dataLen = strlen(args[1].value.strVal);
  } else {
    fclose(fp);
    api->ThrowTypedError(api, "TypeError", "writeBytes: data must be bytes or str");
    return api->MakeVoid();
  }
  size_t written = fwrite(data, 1, dataLen, fp);
  fclose(fp);
  if (written != dataLen) {
    api->ThrowTypedError(api, "OSError", "writeBytes: partial write");
    return api->MakeVoid();
  }
  return api->MakeVoid();
}

LangSlot FsAppendFile(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 2 || args[0].type != LANG_SLOT_STRING) {
    api->ThrowTypedError(api, "TypeError", "appendFile requires (path: str, content: str|bytes)");
    return api->MakeVoid();
  }
  std::string resolvedPath = ResolvePath(args[0].value.strVal);
  FILE *fp = PlatformFopen(resolvedPath.c_str(), "a");
  if (fp == nullptr) {
    api->ThrowTypedError(api, "OSError", "appendFile: cannot open file for appending");
    return api->MakeVoid();
  }
  const char *data = nullptr;
  size_t dataLen = 0;
  if (args[1].type == LANG_SLOT_STRING) {
    data = args[1].value.strVal;
    dataLen = strlen(args[1].value.strVal);
  } else if (args[1].type == LANG_SLOT_BYTES) {
    data = ((LangBytesBuffer *)args[1].value.ptrVal)->data;
    dataLen = ((LangBytesBuffer *)args[1].value.ptrVal)->len;
  } else {
    fclose(fp);
    api->ThrowTypedError(api, "TypeError", "appendFile: content must be str or bytes");
    return api->MakeVoid();
  }
  size_t written = fwrite(data, 1, dataLen, fp);
  fclose(fp);
  if (written != dataLen) {
    api->ThrowTypedError(api, "OSError", "appendFile: partial write");
    return api->MakeVoid();
  }
  return api->MakeVoid();
}

LangSlot FsRemoveTree(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    api->ThrowTypedError(api, "TypeError", "removeTree requires a string path");
    return api->MakeVoid();
  }
  std::string resolvedPath = ResolvePath(args[0].value.strVal);
  std::error_code ec;
  if (!std::filesystem::exists(resolvedPath, ec)) {
    api->ThrowTypedError(api, "FileNotFoundError", "removeTree: path does not exist");
    return api->MakeVoid();
  }
  std::filesystem::remove_all(resolvedPath, ec);
  if (ec) {
    api->ThrowTypedError(api, "OSError", "removeTree: failed to remove path");
    return api->MakeVoid();
  }
  return api->MakeVoid();
}

LangSlot FsCopyTree(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 2 || args[0].type != LANG_SLOT_STRING || args[1].type != LANG_SLOT_STRING) {
    api->ThrowTypedError(api, "TypeError", "copyTree requires (src: str, dst: str)");
    return api->MakeVoid();
  }
  std::string srcPath = ResolvePath(args[0].value.strVal);
  std::string dstPath = ResolvePath(args[1].value.strVal);
  std::error_code ec;
  if (!std::filesystem::exists(srcPath, ec)) {
    api->ThrowTypedError(api, "FileNotFoundError", "copyTree: source does not exist");
    return api->MakeVoid();
  }
  if (std::filesystem::exists(dstPath, ec) && !std::filesystem::is_empty(dstPath, ec)) {
    api->ThrowTypedError(api, "FileExistsError", "copyTree: destination exists and is not empty");
    return api->MakeVoid();
  }
  std::filesystem::copy(srcPath, dstPath, std::filesystem::copy_options::recursive, ec);
  if (ec) {
    api->ThrowTypedError(api, "OSError", "copyTree: failed to copy");
    return api->MakeVoid();
  }
  return api->MakeVoid();
}

LangSlot FsIslink(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    return api->MakeBool(0);
  }
  std::string resolvedPath = ResolvePath(args[0].value.strVal);
  std::error_code ec;
  return api->MakeBool(std::filesystem::is_symlink(resolvedPath, ec) ? 1 : 0);
}

LangSlot FsStat(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    api->ThrowTypedError(api, "TypeError", "stat requires a string path");
    return api->MakeVoid();
  }
  std::string resolvedPath = ResolvePath(args[0].value.strVal);
  struct stat st;
  if (PlatformStat(resolvedPath.c_str(), &st) != 0) {
    api->ThrowTypedError(api, "FileNotFoundError", "stat: path does not exist");
    return api->MakeVoid();
  }
  LangSlot result = api->MakeObject(api);
  api->SetAttr(api, result.value.objVal, "size", api->MakeInt(S_ISDIR(st.st_mode) ? -1 : static_cast<long>(st.st_size)));
  api->SetAttr(api, result.value.objVal, "isDir", api->MakeBool(S_ISDIR(st.st_mode) ? 1 : 0));
  api->SetAttr(api, result.value.objVal, "isFile", api->MakeBool(S_ISREG(st.st_mode) ? 1 : 0));
  api->SetAttr(api, result.value.objVal, "isLink", api->MakeBool(0));
  api->SetAttr(api, result.value.objVal, "mode", api->MakeInt(static_cast<long>(st.st_mode)));
  api->SetAttr(api, result.value.objVal, "mtime", api->MakeFloat(static_cast<double>(st.st_mtime)));
  api->SetAttr(api, result.value.objVal, "ctime", api->MakeFloat(static_cast<double>(st.st_ctime)));
  api->SetAttr(api, result.value.objVal, "atime", api->MakeFloat(static_cast<double>(st.st_atime)));
  return result;
}

LangSlot FsChmod(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 2 || args[0].type != LANG_SLOT_STRING || args[1].type != LANG_SLOT_INT) {
    api->ThrowTypedError(api, "TypeError", "chmod requires (path: str, mode: int)");
    return api->MakeVoid();
  }
  std::string resolvedPath = ResolvePath(args[0].value.strVal);
  if (chmod(resolvedPath.c_str(), static_cast<mode_t>(args[1].value.intVal)) != 0) {
    api->ThrowTypedError(api, "OSError", "chmod: failed to change permissions");
    return api->MakeVoid();
  }
  return api->MakeVoid();
}

LangSlot FsTouch(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    api->ThrowTypedError(api, "TypeError", "touch requires a string path");
    return api->MakeVoid();
  }
  std::string resolvedPath = ResolvePath(args[0].value.strVal);
  FILE *fp = PlatformFopen(resolvedPath.c_str(), "a");
  if (fp == nullptr) {
    api->ThrowTypedError(api, "OSError", "touch: cannot create or touch file");
    return api->MakeVoid();
  }
  fclose(fp);
  return api->MakeVoid();
}

LangSlot FsScandir(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    api->ThrowTypedError(api, "TypeError", "scandir requires a string path");
    return api->MakeVoid();
  }
  std::string resolvedPath = ResolvePath(args[0].value.strVal);
  std::error_code ec;
  if (!std::filesystem::is_directory(resolvedPath, ec)) {
    if (!std::filesystem::exists(resolvedPath, ec)) {
      api->ThrowTypedError(api, "FileNotFoundError", "scandir: directory does not exist");
    } else {
      api->ThrowTypedError(api, "NotADirectoryError", "scandir: path is not a directory");
    }
    return api->MakeVoid();
  }
  LangSlot result = api->MakeList(api);
  for (auto &entry : std::filesystem::directory_iterator(resolvedPath, ec)) {
    LangSlot item = api->MakeObject(api);
    std::string name = entry.path().filename().string();
    api->SetAttr(api, item.value.objVal, "name", api->MakeString(name.c_str()));
    api->SetAttr(api, item.value.objVal, "isDir", api->MakeBool(entry.is_directory(ec) ? 1 : 0));
    api->SetAttr(api, item.value.objVal, "isFile", api->MakeBool(entry.is_regular_file(ec) ? 1 : 0));
    api->SetAttr(api, item.value.objVal, "isLink", api->MakeBool(entry.is_symlink(ec) ? 1 : 0));
    auto fsize = entry.file_size(ec);
    api->SetAttr(api, item.value.objVal, "size", api->MakeInt(fsize != static_cast<uintmax_t>(-1) ? static_cast<long>(fsize) : -1));
    api->ListAppend(api, &result, item);
  }
  return result;
}

LangSlot FsWalk(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    api->ThrowTypedError(api, "TypeError", "walk requires a string path");
    return api->MakeVoid();
  }
  std::string resolvedPath = ResolvePath(args[0].value.strVal);
  std::error_code ec;
  if (!std::filesystem::is_directory(resolvedPath, ec)) {
    if (!std::filesystem::exists(resolvedPath, ec)) {
      api->ThrowTypedError(api, "FileNotFoundError", "walk: directory does not exist");
    } else {
      api->ThrowTypedError(api, "NotADirectoryError", "walk: path is not a directory");
    }
    return api->MakeVoid();
  }
  LangSlot result = api->MakeList(api);
  for (auto &dirEntry : std::filesystem::recursive_directory_iterator(resolvedPath, ec)) {
    if (dirEntry.is_directory(ec)) {
      LangSlot item = api->MakeList(api);
      std::string dirPath = dirEntry.path().string();
      LangSlot dirs = api->MakeList(api);
      LangSlot files = api->MakeList(api);
      for (auto &child : std::filesystem::directory_iterator(dirEntry.path(), ec)) {
        std::string childName = child.path().filename().string();
        if (child.is_directory(ec)) {
          api->ListAppend(api, &dirs, api->MakeString(childName.c_str()));
        } else {
          api->ListAppend(api, &files, api->MakeString(childName.c_str()));
        }
      }
      api->ListAppend(api, &item, api->MakeString(dirPath.c_str()));
      api->ListAppend(api, &item, dirs);
      api->ListAppend(api, &item, files);
      api->ListAppend(api, &result, item);
    }
  }
  // Also include the root directory itself
  {
    LangSlot item = api->MakeList(api);
    LangSlot dirs = api->MakeList(api);
    LangSlot files = api->MakeList(api);
    for (auto &child : std::filesystem::directory_iterator(resolvedPath, ec)) {
      std::string childName = child.path().filename().string();
      if (child.is_directory(ec)) {
        api->ListAppend(api, &dirs, api->MakeString(childName.c_str()));
      } else {
        api->ListAppend(api, &files, api->MakeString(childName.c_str()));
      }
    }
    api->ListAppend(api, &item, api->MakeString(resolvedPath.c_str()));
    api->ListAppend(api, &item, dirs);
    api->ListAppend(api, &item, files);
    api->ListAppend(api, &result, item);
  }
  return result;
}

// ========== File object new methods ==========

LangSlot FsFileFlush(LangModuleApi *api, LangSlot *args, int argc) {
  FsContext *ctx = GetFileCtx(api);
  if (ctx == nullptr || !ctx->isOpen) {
    api->ThrowTypedError(api, "OSError", "file.flush: file is not open");
    return api->MakeVoid();
  }
  fflush(ctx->fileHandle);
  return api->MakeVoid();
}

LangSlot FsFileTruncate(LangModuleApi *api, LangSlot *args, int argc) {
  FsContext *ctx = GetFileCtx(api);
  if (ctx == nullptr || !ctx->isOpen) {
    api->ThrowTypedError(api, "OSError", "file.truncate: file is not open");
    return api->MakeVoid();
  }
  long newSize = -1;
  if (argc >= 2 && args[1].type == LANG_SLOT_INT) {
    newSize = static_cast<long>(args[1].value.intVal);
  } else {
    newSize = ftell(ctx->fileHandle);
  }
  if (newSize < 0) {
    api->ThrowTypedError(api, "ValueError", "file.truncate: invalid size");
    return api->MakeVoid();
  }
#ifdef _WIN32
  _chsize(fileno(ctx->fileHandle), newSize);
#else
  ftruncate(fileno(ctx->fileHandle), newSize);
#endif
  return api->MakeVoid();
}

LangSlot FsFileFileno(LangModuleApi *api, LangSlot *args, int argc) {
  FsContext *ctx = GetFileCtx(api);
  if (ctx == nullptr || !ctx->isOpen) {
    api->ThrowTypedError(api, "OSError", "file.fileno: file is not open");
    return api->MakeInt(-1);
  }
  return api->MakeInt(fileno(ctx->fileHandle));
}
