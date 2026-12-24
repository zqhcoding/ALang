#include "debug_adapter.h"

#include <cstring>
#include <string>

// RaiseError wrappers: assemble the length-prefixed report on the stack and
// hand it to the VM's error channel (the report fires as a typed exception
// at the call boundary; the caller returns right after).
static void RaiseErr(LangModuleApi *api, const char *typeName, const char *msg) {
  LangErrorInfo info{};
  info.structSize = sizeof(LangErrorInfo);
  info.typeName = typeName;
  info.msg = msg;
  api->RaiseError(api, &info);
}

LangSlot DebugBreakPoint(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc < 2 || args[0].type != LANG_SLOT_STRING || args[1].type != LANG_SLOT_INT) {
    RaiseErr(api, "TypeError", "breakPoint requires (filename: str, lineno: int)");
    return api->MakeVoid(api);
  }
  // Store breakpoint via SetBreakPoint API
  api->debug->SetBreakPoint(api, args[0].value.strVal, static_cast<int>(args[1].value.intVal));
  return api->MakeVoid(api);
}

LangSlot DebugClearBreakPoint(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc < 2 || args[0].type != LANG_SLOT_STRING || args[1].type != LANG_SLOT_INT) {
    RaiseErr(api, "TypeError", "clearBreakPoint requires (filename: str, lineno: int)");
    return api->MakeVoid(api);
  }
  api->debug->ClearBreakPoint(api, args[0].value.strVal, static_cast<int>(args[1].value.intVal));
  return api->MakeVoid(api);
}

LangSlot DebugClearAllBreakPoints(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  api->debug->ClearAllBreakPoints(api);
  return api->MakeVoid(api);
}

LangSlot DebugBreakPoints(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  // Return a list of [filename, lineno] pairs
  LangSlot list = api->NewContainer(api, LANG_CONTAINER_LIST);
  int bpCount = api->debug->GetBreakPointCount(api);
  for (int i = 0; i < bpCount; ++i) {
    LangSlot bp = api->debug->GetBreakPointAt(api, i);
    api->Set(api, list, api->MakeVoid(api), bp, LANG_SET_APPEND);
  }
  return list;
}

LangSlot DebugWhere(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  // Return stack trace as a list of dicts
  LangSlot list = api->NewContainer(api, LANG_CONTAINER_LIST);
  int depth = api->debug->GetFrameDepth(api);
  for (int i = depth - 1; i >= 0; --i) {
    LangSlot frameDict = api->debug->GetFrameInfo(api, i);
    api->Set(api, list, api->MakeVoid(api), frameDict, LANG_SET_APPEND);
  }
  return list;
}

LangSlot DebugStep(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  api->debug->SetDebugStepMode(api, 1);  // Step into: stop at every line
  return api->MakeVoid(api);
}

LangSlot DebugNext(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  api->debug->SetDebugStepMode(api, 2);  // Step over: stop at next line in same frame
  return api->MakeVoid(api);
}

LangSlot DebugContinueExec(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  api->debug->SetDebugStepMode(api, 0);  // Continue: run until next breakpoint
  return api->MakeVoid(api);
}

LangSlot DebugPrintExpr(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    RaiseErr(api, "TypeError", "printExpr requires an expression string");
    return api->MakeVoid(api);
  }
  // Empty expression returns void
  if (args[0].value.strVal[0] == '\0') {
    return api->MakeVoid(api);
  }
  // When paused in a debug callback, evaluate at the paused frame (excluding callback frames).
  // When not paused, evaluate at the topmost frame.
  int pausedDepth = api->debug->GetPausedFrameDepth(api);
  int evalDepth = (pausedDepth > 0) ? (pausedDepth - 1) : (api->debug->GetFrameDepth(api) - 1);
  return api->debug->EvalInFrame(api, evalDepth, args[0].value.strVal);
}

LangSlot DebugSetHook(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  // debug.setHook(fn) installs the callback; debug.setHook(void) clears it -
  // the symmetric release the registration contract requires. The VM-side
  // SetDebugCallback stores any slot, so a void drops the stored function
  // (and its reference) and deactivates the hook.
  if (argc >= 1 && args[0].type == LANG_SLOT_VOID) {
    api->debug->SetDebugCallback(api, api->MakeVoid(api));
    return api->MakeVoid(api);
  }
  if (argc < 1 || args[0].type != LANG_SLOT_FUNCTION) {
    RaiseErr(api, "TypeError", "setHook requires a function argument (or void to clear)");
    return api->MakeVoid(api);
  }
  api->debug->SetDebugCallback(api, args[0]);
  return api->MakeVoid(api);
}

LangSlot DebugClearHook(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)args;
  (void)argc;
  api->debug->SetDebugCallback(api, api->MakeVoid(api));
  return api->MakeVoid(api);
}

LangSlot DebugGetHook(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  return api->debug->GetDebugCallback(api);
}

// debug.locals(frameDepth=0) — returns dict of local variables at the
// specified call frame depth (0 = innermost user frame).
LangSlot DebugLocals(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  int depth = 0;
  if (argc >= 1) {
    if (args[0].type != LANG_SLOT_INT) {
      RaiseErr(api, "TypeError", "locals: frameDepth must be an int");
      return api->NewContainer(api, LANG_CONTAINER_DICT);
    }
    depth = static_cast<int>(args[0].value.intVal);
  }
  // Use GetFrameInfo which returns a dict with a "locals" sub-dict
  int totalDepth = api->debug->GetFrameDepth(api);
  if (totalDepth <= 0) {
    return api->NewContainer(api, LANG_CONTAINER_DICT);
  }
  int frameIndex = totalDepth - 1 - depth;
  if (frameIndex < 0) {
    frameIndex = 0;
  }
  LangSlot frameInfo = api->debug->GetFrameInfo(api, frameIndex);
  // GetFrameInfo returns a dict with "locals" key
  if (frameInfo.type == LANG_SLOT_OBJECT) {
    LangSlot locals = api->Get(api, LangSlotObject(frameInfo.value.ptrVal),
                               api->MakeString(api, "locals", strlen("locals")), LANG_READ_HAND_OUT);
    if (locals.type == LANG_SLOT_OBJECT) {
      return locals;
    }
  }
  return api->NewContainer(api, LANG_CONTAINER_DICT);
}

// debug.runUntilBreak() — continue execution until next breakpoint/step
LangSlot DebugRunUntilBreak(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  api->debug->SetDebugStepMode(api, 0);  // Continue: run until next breakpoint
  return api->MakeVoid(api);
}