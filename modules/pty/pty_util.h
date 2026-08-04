#ifndef __PTY_UTIL_H__
#define __PTY_UTIL_H__

#include "lang_module.h"

#include <string>
#include <vector>

// Collect argv from an ALang list slot into a std::vector<std::string>.
// Each string is copied because ApiListIter frees the underlying strings
// after each callback. Returns 0 on success, -1 on failure (non-string
// element or empty list).
static inline int BuildArgvFromList(LangModuleApi *api, LangSlot *listSlot, std::vector<std::string> &argv) {
  struct Ctx {
    std::vector<std::string> *argv;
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
      ctx->argv->push_back(std::string(elem->value.strVal));
      return 0;
    },
    &ctx);

  if (ctx.hasError) {
    return -1;
  }
  if (argv.empty()) {
    return -1;
  }
  return 0;
}

#endif  // __PTY_UTIL_H__
