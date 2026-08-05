#include "pty_adapter.h"
#include "pty_context.h"
#include "blocking_queue.h"
#include "coro_completion.h"

#ifdef __APPLE__
#include <util.h>
#else
#include <pty.h>
#endif
#include <sys/ioctl.h>
#include <sys/poll.h>
#include <sys/wait.h>
#include <signal.h>

static LangSlot PtyFinalize(LangModuleApi *api, LangSlot *args, int argc);
#include <unistd.h>

#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

static const int kPtyBufSize = 65536;
static const int kDefaultRows = 24;
static const int kDefaultCols = 80;

static int GetMasterFd(LangModuleApi *api, void *obj) {
  LangSlot fdSlot = api->GetAttr(api, obj, "__masterFd");
  if (fdSlot.type != LANG_SLOT_INT) {
    return -1;
  }
  return static_cast<int>(fdSlot.value.intVal);
}

static pid_t GetChildPid(LangModuleApi *api, void *obj) {
  LangSlot pidSlot = api->GetAttr(api, obj, "__childPid");
  if (pidSlot.type != LANG_SLOT_INT) {
    return -1;
  }
  return static_cast<pid_t>(pidSlot.value.intVal);
}

static int BuildArgvFromList(LangModuleApi *api, LangSlot *listSlot, std::vector<const char *> &argv) {
  struct Ctx {
    std::vector<const char *> *argv;
    bool hasError;
  };
  Ctx ctx;
  ctx.argv = &argv;
  ctx.hasError = false;

  api->ListIter(
    api, listSlot,
    [](LangModuleApi *api, LangSlot *elem, void *userCtx) -> int {
      auto *ctx = static_cast<Ctx *>(userCtx);
      if (elem->type != LANG_SLOT_STRING) {
        ctx->hasError = true;
        return 1;
      }
      // ApiListIter frees the strVal after the callback returns, so we must
      // strdup to keep the pointer valid for execvp in the forked child.
      ctx->argv->push_back(strdup(elem->value.strVal));
      return 0;
    },
    &ctx);

  if (ctx.hasError) {
    return -1;
  }
  if (argv.empty()) {
    return -1;
  }
  argv.push_back(nullptr);
  return 0;
}

// ========== PtyOpen ==========

LangSlot PtyOpen(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_OBJECT) {
    api->ThrowError(api, "pty.open: first argument must be an array of strings");
    return api->MakeVoid();
  }

  int rows = kDefaultRows;
  int cols = kDefaultCols;
  int nextArg = 1;
  if (argc > nextArg && args[nextArg].type == LANG_SLOT_INT) {
    rows = static_cast<int>(args[nextArg].value.intVal);
    ++nextArg;
  }
  if (argc > nextArg && args[nextArg].type == LANG_SLOT_INT) {
    cols = static_cast<int>(args[nextArg].value.intVal);
    ++nextArg;
  }

  std::vector<const char *> argv;
  if (BuildArgvFromList(api, &args[0], argv) != 0) {
    for (auto *s : argv) { free((void *)s); }
    api->ThrowError(api, "pty.open: argv must be a non-empty array of strings");
    return api->MakeVoid();
  }

  struct winsize ws;
  ws.ws_row = static_cast<unsigned short>(rows);
  ws.ws_col = static_cast<unsigned short>(cols);
  ws.ws_xpixel = 0;
  ws.ws_ypixel = 0;

  int masterFd;
  pid_t childPid = forkpty(&masterFd, nullptr, nullptr, &ws);
  if (childPid == -1) {
    for (auto *s : argv) { free((void *)s); }
    api->ThrowError(api, "pty.open: forkpty failed");
    return api->MakeVoid();
  }

  if (childPid == 0) {
    // Child process — execvp replaces the process image, so strdup'd strings
    // are consumed by the new program. No need to free in child.
    std::vector<char *> childArgv;
    childArgv.reserve(argv.size());
    for (auto *s : argv) {
      if (s != nullptr) {
        childArgv.push_back(const_cast<char *>(s));
      }
    }
    childArgv.push_back(nullptr);

    execvp(childArgv[0], childArgv.data());
    _exit(127);
  }

  // Parent — free the strdup'd argv strings (child has its own copy via fork)
  for (auto *s : argv) { free((void *)s); }

  LangSlot obj = api->MakeObject(api);
  if (obj.type != LANG_SLOT_OBJECT) {
    close(masterFd);
    kill(childPid, SIGTERM);
    return api->MakeVoid();
  }

  api->SetAttr(api, obj.value.objVal, "__masterFd", api->MakeInt(static_cast<long>(masterFd)));
  api->SetAttr(api, obj.value.objVal, "__childPid", api->MakeInt(static_cast<long>(childPid)));

  api->RegisterObjectMethod(api, obj.value.objVal, "write", PtyWrite, 1);
  api->RegisterObjectMethod(api, obj.value.objVal, "read", PtyRead, 0);
  api->RegisterObjectMethod(api, obj.value.objVal, "poll", PtyPoll, 0);
  api->RegisterObjectMethod(api, obj.value.objVal, "pid", PtyPid, 0);
  api->RegisterObjectMethod(api, obj.value.objVal, "wait", PtyWait, 0);
  api->RegisterObjectMethod(api, obj.value.objVal, "close", PtyClose, 0);
  api->RegisterObjectMethod(api, obj.value.objVal, "setSize", PtySetSize, 2);
  api->RegisterObjectMethod(api, obj.value.objVal, "fd", PtyFd, 0);
  api->RegisterObjectMethod(api, obj.value.objVal, "__finalize", PtyFinalize, 0);

  return obj;
}

// ========== PtyWrite ==========

LangSlot PtyWrite(LangModuleApi *api, LangSlot *args, int argc) {
  void *obj = api->namespaceObj;
  int masterFd = GetMasterFd(api, obj);
  if (masterFd < 0) {
    api->ThrowError(api, "pty.write: PTY is not open");
    return api->MakeVoid();
  }

  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    api->ThrowError(api, "pty.write: argument must be a string");
    return api->MakeVoid();
  }

  const char *data = args[0].value.strVal;
  size_t len = strlen(data);
  if (len == 0) {
    return api->MakeVoid();
  }

  ssize_t written = write(masterFd, data, len);
  if (written < 0) {
    api->ThrowError(api, "pty.write: write failed");
    return api->MakeVoid();
  }

  return api->MakeVoid();
}

// ========== PtyRead ==========

LangSlot PtyRead(LangModuleApi *api, LangSlot *args, int argc) {
  if (api->resumeContext != nullptr) {
    PtyAsyncContext *ctx = static_cast<PtyAsyncContext *>(api->resumeContext);
    LangSlot result;
    if (ctx->errorMsg != nullptr) {
      result = api->MakeString("");
      api->ThrowError(api, ctx->errorMsg);
    } else if (ctx->resultStr != nullptr) {
      result = api->MakeString(ctx->resultStr);
    } else {
      result = api->MakeString("");
    }
    free(ctx->resultStr);
    free(ctx->errorMsg);
    free(ctx);
    return result;
  }

  void *obj = api->namespaceObj;
  int masterFd = GetMasterFd(api, obj);
  if (masterFd < 0) {
    api->ThrowError(api, "pty.read: PTY is not open");
    return api->MakeString("");
  }

  int timeoutMs = 1000;
  if (argc >= 1 && args[0].type == LANG_SLOT_INT) {
    timeoutMs = static_cast<int>(args[0].value.intVal);
    if (timeoutMs < 0) {
      timeoutMs = 0;
    }
  }

  if (api->heapFrame == nullptr) {
    char buf[kPtyBufSize];
    struct pollfd pfd;
    pfd.fd = masterFd;
    pfd.events = POLLIN;
    int ret = poll(&pfd, 1, timeoutMs);
    if (ret > 0) {
      ssize_t n = read(masterFd, buf, sizeof(buf) - 1);
      if (n > 0) {
        buf[n] = '\0';
        return api->MakeString(buf);
      }
    }
    return api->MakeString("");
  }

  CoroCompletionHub::Instance().Initialize(api);

  PtyAsyncContext *ctx = static_cast<PtyAsyncContext *>(calloc(1, sizeof(PtyAsyncContext)));
  if (ctx == nullptr) {
    api->ThrowError(api, "pty.read: allocation failed");
    return api->MakeString("");
  }
  ctx->alangCoro = api->heapFrame;
  ctx->alangApi = api;
  ctx->masterFd = masterFd;
  ctx->timeoutMs = timeoutMs;

  BlockingWorkQueue::Instance().Submit({
    .func =
      [](void *c) {
        auto *pc = static_cast<PtyAsyncContext *>(c);
        char buf[kPtyBufSize];
        struct pollfd pfd;
        pfd.fd = pc->masterFd;
        pfd.events = POLLIN;
        int ret = poll(&pfd, 1, pc->timeoutMs);
        if (ret > 0) {
          ssize_t n = read(pc->masterFd, buf, sizeof(buf) - 1);
          if (n > 0) {
            buf[n] = '\0';
            pc->resultStr = strdup(buf);
          }
        } else if (ret < 0) {
          pc->errorMsg = strdup("pty.read: poll failed");
        }
      },
    .ctx = ctx,
    .onComplete =
      [](void *c) {
        CoroCompletionHub::Instance().PostCompletion(
          [](void *c2) {
            auto *pc = static_cast<PtyAsyncContext *>(c2);
            auto *api = static_cast<LangModuleApi *>(pc->alangApi);
            api->CoroUnblock(api, pc->alangCoro, pc);
          },
          c);
      },
  });

  api->CoroBlock(api, ctx);
  return api->MakeString("");
}

// ========== PtyPoll ==========

LangSlot PtyPoll(LangModuleApi *api, LangSlot *args, int argc) {
  void *obj = api->namespaceObj;
  pid_t childPid = GetChildPid(api, obj);
  if (childPid < 0) {
    return api->MakeBool(0);
  }

  int status;
  pid_t result = waitpid(childPid, &status, WNOHANG);
  if (result == 0) {
    return api->MakeBool(1);
  }
  return api->MakeBool(0);
}

// ========== PtyPid ==========

LangSlot PtyPid(LangModuleApi *api, LangSlot *args, int argc) {
  void *obj = api->namespaceObj;
  pid_t childPid = GetChildPid(api, obj);
  return api->MakeInt(static_cast<long>(childPid));
}

// ========== PtyWait ==========

LangSlot PtyWait(LangModuleApi *api, LangSlot *args, int argc) {
  void *obj = api->namespaceObj;
  pid_t childPid = GetChildPid(api, obj);
  if (childPid < 0) {
    return api->MakeInt(-1);
  }

  int status;
  if (waitpid(childPid, &status, 0) < 0) {
    return api->MakeInt(-1);
  }
  return api->MakeInt(static_cast<long>(status));
}

// ========== PtyClose ==========

static LangSlot PtyFinalize(LangModuleApi *api, LangSlot *args, int argc) {
  void *obj = api->namespaceObj;
  LangSlot fdSlot = api->GetAttr(api, obj, "__masterFd");
  if (fdSlot.type == LANG_SLOT_INT && fdSlot.value.intVal >= 0) {
    close(static_cast<int>(fdSlot.value.intVal));
  }
  pid_t childPid = GetChildPid(api, obj);
  if (childPid > 0) {
    kill(childPid, SIGTERM);
    int status;
    waitpid(childPid, &status, 0);
  }
  return api->MakeVoid();
}

LangSlot PtyClose(LangModuleApi *api, LangSlot *args, int argc) {
  void *obj = api->namespaceObj;

  LangSlot fdSlot = api->GetAttr(api, obj, "__masterFd");
  if (fdSlot.type == LANG_SLOT_INT && fdSlot.value.intVal >= 0) {
    int masterFd = static_cast<int>(fdSlot.value.intVal);
    close(masterFd);
    api->SetAttr(api, obj, "__masterFd", api->MakeInt(-1));
  }

  pid_t childPid = GetChildPid(api, obj);
  if (childPid > 0) {
    kill(childPid, SIGTERM);
    int status;
    waitpid(childPid, &status, 0);
    api->SetAttr(api, obj, "__childPid", api->MakeInt(-1));
  }

  return api->MakeVoid();
}

// ========== PtySetSize ==========

LangSlot PtySetSize(LangModuleApi *api, LangSlot *args, int argc) {
  void *obj = api->namespaceObj;
  int masterFd = GetMasterFd(api, obj);
  if (masterFd < 0) {
    api->ThrowError(api, "pty.setSize: PTY is not open");
    return api->MakeVoid();
  }

  if (argc < 2 || args[0].type != LANG_SLOT_INT || args[1].type != LANG_SLOT_INT) {
    api->ThrowError(api, "pty.setSize: arguments must be (rows, cols)");
    return api->MakeVoid();
  }

  struct winsize ws;
  ws.ws_row = static_cast<unsigned short>(args[0].value.intVal);
  ws.ws_col = static_cast<unsigned short>(args[1].value.intVal);
  ws.ws_xpixel = 0;
  ws.ws_ypixel = 0;

  ioctl(masterFd, TIOCSWINSZ, &ws);
  return api->MakeVoid();
}

// ========== PtyFd ==========

LangSlot PtyFd(LangModuleApi *api, LangSlot *args, int argc) {
  void *obj = api->namespaceObj;
  int masterFd = GetMasterFd(api, obj);
  return api->MakeInt(static_cast<long>(masterFd));
}
