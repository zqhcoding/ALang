#include "os_adapter.h"
#include "os_context.h"
#include "blocking_queue.h"
#include "coro_completion.h"

#include <cstdlib>
#include <cstring>
#include <string>
#include <unistd.h>
#include <sys/utsname.h>
#include <sys/ioctl.h>

LangSlot OsGetenv(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    return api->MakeString("");
  }
  const char *val = getenv(args[0].value.strVal);
  if (val == nullptr) {
    return api->MakeString("");
  }
  return api->MakeString(val);
}

LangSlot OsSetenv(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 2 || args[0].type != LANG_SLOT_STRING || args[1].type != LANG_SLOT_STRING) {
    return api->MakeBool(0);
  }
  return api->MakeBool(setenv(args[0].value.strVal, args[1].value.strVal, 1) == 0);
}

LangSlot OsUnsetenv(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    return api->MakeBool(0);
  }
  return api->MakeBool(unsetenv(args[0].value.strVal) == 0);
}

LangSlot OsSystem(LangModuleApi *api, LangSlot *args, int argc) {
  // Resume: extract result and return
  if (api->resumeContext != nullptr) {
    OsAsyncContext *ctx = (OsAsyncContext *)api->resumeContext;
    LangSlot result = api->MakeInt(ctx->resultInt);
    if (ctx->errorMsg != nullptr) {
      api->ThrowError(api, ctx->errorMsg);
    }
    OsAsyncContextFree(ctx);
    return result;
  }

  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    return api->MakeInt(-1);
  }

  // Not in coroutine context — synchronous fallback
  if (api->heapFrame == nullptr) {
    int result = system(args[0].value.strVal);
    return api->MakeInt(static_cast<long>(result));
  }

  // First call: create context, dispatch to background thread, yield
  OsAsyncContext *ctx = OsAsyncContextNew();
  ctx->alangCoro = api->heapFrame;
  ctx->alangApi = api;
  ctx->cmd = strdup(args[0].value.strVal);
  ctx->resultInt = -1;

  CoroCompletionHub::Instance().Initialize();
  CoroCompletionHub::Instance().RegisterStandalonePumpIfNeeded(api);

  BlockingWorkQueue::Instance().Submit({
    .func = [](void *c) {
      auto *oc = (OsAsyncContext *)c;
      oc->resultInt = static_cast<long>(system(oc->cmd));
    },
    .ctx = ctx,
    .onComplete = [](void *c) {
      CoroCompletionHub::Instance().PostCompletion(
        [](void *c2) {
          auto *oc = (OsAsyncContext *)c2;
          auto *api = (LangModuleApi *)oc->alangApi;
          api->CoroUnblock(api, oc->alangCoro, oc);
        },
        c);
    },
  });

  api->CoroBlock(api, ctx);
  return api->MakeInt(-1);
}

LangSlot OsPopen(LangModuleApi *api, LangSlot *args, int argc) {
  // Resume: extract result string and return
  if (api->resumeContext != nullptr) {
    OsAsyncContext *ctx = (OsAsyncContext *)api->resumeContext;
    if (ctx->errorMsg != nullptr) {
      api->ThrowError(api, ctx->errorMsg);
      OsAsyncContextFree(ctx);
      return api->MakeString("");
    }
    LangSlot result;
    if (ctx->resultStr != nullptr) {
      result = api->MakeString(ctx->resultStr);
    } else {
      result = api->MakeString("");
    }
    OsAsyncContextFree(ctx);
    return result;
  }

  if (argc < 2 || args[0].type != LANG_SLOT_STRING || args[1].type != LANG_SLOT_STRING) {
    return api->MakeString("");
  }

  // Not in coroutine context — synchronous fallback
  if (api->heapFrame == nullptr) {
    FILE *fp = popen(args[0].value.strVal, args[1].value.strVal);
    if (fp == nullptr) {
      return api->MakeString("");
    }
    std::string output;
    char buf[4096];
    while (fgets(buf, sizeof(buf), fp) != nullptr) {
      output += buf;
    }
    pclose(fp);
    return api->MakeString(output.c_str());
  }

  // First call: create context, dispatch to background thread, yield
  OsAsyncContext *ctx = OsAsyncContextNew();
  ctx->alangCoro = api->heapFrame;
  ctx->alangApi = api;
  ctx->cmd = strdup(args[0].value.strVal);
  ctx->mode = strdup(args[1].value.strVal);
  ctx->resultStr = nullptr;
  ctx->resultStrLen = 0;

  CoroCompletionHub::Instance().Initialize();
  CoroCompletionHub::Instance().RegisterStandalonePumpIfNeeded(api);

  BlockingWorkQueue::Instance().Submit({
    .func = [](void *c) {
      auto *oc = (OsAsyncContext *)c;
      FILE *fp = popen(oc->cmd, oc->mode);
      if (fp == nullptr) {
        oc->errorMsg = strdup("popen failed");
        return;
      }
      std::string output;
      char buf[4096];
      while (fgets(buf, sizeof(buf), fp) != nullptr) {
        output += buf;
      }
      oc->resultInt = static_cast<long>(pclose(fp));
      oc->resultStrLen = static_cast<int>(output.size());
      oc->resultStr = (char *)malloc(output.size() + 1);
      memcpy(oc->resultStr, output.c_str(), output.size());
      oc->resultStr[output.size()] = '\0';
    },
    .ctx = ctx,
    .onComplete = [](void *c) {
      CoroCompletionHub::Instance().PostCompletion(
        [](void *c2) {
          auto *oc = (OsAsyncContext *)c2;
          auto *api = (LangModuleApi *)oc->alangApi;
          api->CoroUnblock(api, oc->alangCoro, oc);
        },
        c);
    },
  });

  api->CoroBlock(api, ctx);
  return api->MakeString("");
}

LangSlot OsGetcwd(LangModuleApi *api, LangSlot *args, int argc) {
  char buf[4096];
  if (getcwd(buf, sizeof(buf)) == nullptr) {
    return api->MakeString("");
  }
  return api->MakeString(buf);
}

LangSlot OsChdir(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    return api->MakeBool(0);
  }
  return api->MakeBool(chdir(args[0].value.strVal) == 0);
}

LangSlot OsUname(LangModuleApi *api, LangSlot *args, int argc) {
  struct utsname info;
  if (uname(&info) != 0) {
    return api->MakeDict(api);
  }
  LangSlot dict = api->MakeDict(api);
  api->DictPut(api, &dict, api->MakeString("sysname"), api->MakeString(info.sysname));
  api->DictPut(api, &dict, api->MakeString("nodename"), api->MakeString(info.nodename));
  api->DictPut(api, &dict, api->MakeString("release"), api->MakeString(info.release));
  api->DictPut(api, &dict, api->MakeString("version"), api->MakeString(info.version));
  api->DictPut(api, &dict, api->MakeString("machine"), api->MakeString(info.machine));
  return dict;
}

LangSlot OsPid(LangModuleApi *api, LangSlot *args, int argc) {
  return api->MakeInt(static_cast<long>(getpid()));
}

LangSlot OsPpid(LangModuleApi *api, LangSlot *args, int argc) {
  return api->MakeInt(static_cast<long>(getppid()));
}

LangSlot OsGetTermSize(LangModuleApi *api, LangSlot *args, int argc) {
  struct winsize ws;
  if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == -1) {
    LangSlot dict = api->MakeDict(api);
    api->DictPut(api, &dict, api->MakeString("cols"), api->MakeInt(80));
    api->DictPut(api, &dict, api->MakeString("rows"), api->MakeInt(24));
    return dict;
  }
  LangSlot dict = api->MakeDict(api);
  api->DictPut(api, &dict, api->MakeString("cols"), api->MakeInt(static_cast<long>(ws.ws_col)));
  api->DictPut(api, &dict, api->MakeString("rows"), api->MakeInt(static_cast<long>(ws.ws_row)));
  return dict;
}
