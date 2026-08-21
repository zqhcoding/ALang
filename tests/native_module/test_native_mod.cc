/**
 * Test native module for A-Lang.
 * Exports functions for basic testing and GC/native-API memory validation.
 */

#include "lang_module.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

static LangSlot NativeAdd(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc != 2) {
    return api->MakeVoid();
  }
  int64_t a = (argc > 0 && args[0].type == LANG_SLOT_INT) ? args[0].value.intVal : 0;
  int64_t b = (argc > 1 && args[1].type == LANG_SLOT_INT) ? args[1].value.intVal : 0;
  return api->MakeInt(a + b);
}

static LangSlot NativeGreet(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc != 1) {
    return api->MakeString("Hello, stranger!");
  }
  const char *name = (args[0].type == LANG_SLOT_STRING) ? args[0].value.strVal : "stranger";
  char buf[256];
  snprintf(buf, sizeof(buf), "Hello, %s!", name);
  return api->MakeString(buf);
}

static LangSlot NativeMakeList(LangModuleApi *api, LangSlot *args, int argc) {
  LangSlot list = api->MakeList(api);
  api->ListAppend(api, &list, api->MakeInt(1));
  api->ListAppend(api, &list, api->MakeInt(2));
  api->ListAppend(api, &list, api->MakeInt(3));
  return list;
}

// make_object() — creates a plain object and returns it
static LangSlot NativeMakeObject(LangModuleApi *api, LangSlot *args, int argc) {
  (void)args;
  (void)argc;
  LangSlot obj = api->MakeObject(api);
  api->SetAttr(api, obj.value.objVal, "value", api->MakeInt(42));
  return obj;
}

// make_big_list(n) — creates a list with n elements (GC/memory test)
static LangSlot NativeMakeBigList(LangModuleApi *api, LangSlot *args, int argc) {
  int64_t n = (argc > 0 && args[0].type == LANG_SLOT_INT) ? args[0].value.intVal : 10;
  LangSlot list = api->MakeList(api);
  for (int64_t i = 0; i < n; ++i) {
    api->ListAppend(api, &list, api->MakeInt(i));
  }
  return list;
}

// make_big_string(n) — creates a string of length n (string RC test)
static LangSlot NativeMakeBigString(LangModuleApi *api, LangSlot *args, int argc) {
  int64_t n = (argc > 0 && args[0].type == LANG_SLOT_INT) ? args[0].value.intVal : 10;
  char *buf = (char *)malloc((size_t)(n + 1));
  if (buf == nullptr) {
    return api->MakeString("");
  }
  memset(buf, 'x', (size_t)n);
  buf[n] = '\0';
  LangSlot result = api->MakeString(buf);
  free(buf);
  return result;
}

// make_dict_n(n) — creates a dict with n entries (dict RC test)
static LangSlot NativeMakeDict(LangModuleApi *api, LangSlot *args, int argc) {
  int64_t n = (argc > 0 && args[0].type == LANG_SLOT_INT) ? args[0].value.intVal : 5;
  LangSlot dict = api->MakeDict(api);
  for (int64_t i = 0; i < n; ++i) {
    char key[32];
    snprintf(key, sizeof(key), "k%lld", (long long)i);
    api->DictPut(api, &dict, api->MakeString(key), api->MakeInt(i * 10));
  }
  return dict;
}

// make_set_n(n) — creates a set with n members (set RC test)
static LangSlot NativeMakeSet(LangModuleApi *api, LangSlot *args, int argc) {
  int64_t n = (argc > 0 && args[0].type == LANG_SLOT_INT) ? args[0].value.intVal : 5;
  LangSlot set = api->MakeSet(api);
  for (int64_t i = 0; i < n; ++i) {
    api->SetAdd(api, &set, api->MakeInt(i));
  }
  return set;
}

// return_arg(idx) — returns a copy of the argument at position idx
static LangSlot NativeReturnArg(LangModuleApi *api, LangSlot *args, int argc) {
  int64_t idx = (argc > 0 && args[0].type == LANG_SLOT_INT) ? args[0].value.intVal : 0;
  if (idx >= 0 && idx < (int64_t)argc) {
    LangSlot src = args[(size_t)idx];
    if (src.type == LANG_SLOT_STRING) {
      return api->MakeString(src.value.strVal);
    }
    if (src.type == LANG_SLOT_INT) {
      return api->MakeInt(src.value.intVal);
    }
    if (src.type == LANG_SLOT_FLOAT) {
      return api->MakeFloat(src.value.floatVal);
    }
    if (src.type == LANG_SLOT_BOOL) {
      return api->MakeBool(src.value.boolVal);
    }
    if (src.type == LANG_SLOT_OBJECT) {
      // Create a new object and copy .value attribute as a demonstration
      LangSlot obj = api->MakeObject(api);
      LangSlot val = api->GetAttr(api, src.value.objVal, "value");
      if (val.type != LANG_SLOT_VOID) {
        api->SetAttr(api, obj.value.objVal, "value", val);
      }
      return obj;
    }
  }
  return api->MakeVoid();
}

// return_arg_as_object(obj) — returns the same object arg (defensive test:
// must bypass ApiMakeObject to test VM's defense against over-GcUnref).
// VM should handle this correctly via pointer comparison.
static LangSlot NativeReturnArgAsObject(LangModuleApi *api, LangSlot *args, int argc) {
  (void)api;
  if (argc < 1 || args[0].type != LANG_SLOT_OBJECT) {
    LangSlot v;
    v.type = LANG_SLOT_VOID;
    return v;
  }
  // Return the same pointer without ApiMakeObject: this tests the defensive
  // pointer-comparison in InstDoCall/InstCallMethod.
  LangSlot result;
  result.type = LANG_SLOT_OBJECT;
  result.value.objVal = args[0].value.objVal;
  return result;
}

// return_bytes(bytes) — returns the exact LangSlot payload supplied by the VM.
// This exercises the native argument cleanup path for byte buffers.
static LangSlot NativeReturnBytes(LangModuleApi *api, LangSlot *args, int argc) {
  (void)api;
  if (argc < 1 || args[0].type != LANG_SLOT_BYTES) {
    LangSlot result;
    result.type = LANG_SLOT_VOID;
    return result;
  }
  return args[0];
}

// make_linked_obj(obj) — creates a new object, links args[0] as .ref, returns new object.
static LangSlot NativeMakeLinkedObject(LangModuleApi *api, LangSlot *args, int argc) {
  LangSlot obj = api->MakeObject(api);
  api->SetAttr(api, obj.value.objVal, "value", api->MakeInt(99));
  if (argc > 0 && args[0].type == LANG_SLOT_OBJECT) {
    api->SetAttr(api, obj.value.objVal, "ref", args[0]);
  }
  return obj;
}

// make_temp_obj(count) — creates 'count' temporary objects internally but
// returns only a list of integers. Tests that temp objects' GcRef from
// ApiMakeObject don't leak permanently (GC sweep recovers them).
static LangSlot NativeMakeTempObjects(LangModuleApi *api, LangSlot *args, int argc) {
  int64_t count = (argc > 0 && args[0].type == LANG_SLOT_INT) ? args[0].value.intVal : 10;
  for (int64_t i = 0; i < count; ++i) {
    LangSlot tmp = api->MakeObject(api);
    api->SetAttr(api, tmp.value.objVal, "n", api->MakeInt(i));
    // tmp goes out of scope — GcRef from ApiMakeObject leaks until next GC sweep
  }
  return api->MakeInt(count);
}

// yield_make_object() — yields (CoroBlock), then creates and returns an object
// on resume. Tests the coroutine yield path in InstDoCall for object-returning
// native functions. Uses a zero-delay timer to unblock.
struct YieldObjCtx {
  LangModuleApi *api;
  void *coro;
};

static void OnYieldPostUnblock(void *ctx) {
  auto *data = static_cast<YieldObjCtx *>(ctx);
  data->api->CoroUnblock(data->api, data->coro, data);
  if (data->api->StopEventLoop != nullptr) {
    data->api->StopEventLoop(data->api->GetEventLoop());
  }
}

static LangSlot NativeYieldMakeObject(LangModuleApi *api, LangSlot *args, int argc) {
  (void)args;
  (void)argc;
  // Second call (resume): return the created object
  if (api->resumeContext != nullptr) {
    auto *ctx = static_cast<YieldObjCtx *>(api->resumeContext);
    LangSlot obj = api->MakeObject(api);
    api->SetAttr(api, obj.value.objVal, "value", api->MakeInt(42));
    delete ctx;
    return obj;
  }
  // First call: schedule unblock via posted callback (processed by
  // LangEventLoopProcessPosts, no timer needed) and yield.
  auto *ctx = new YieldObjCtx{api, api->heapFrame};
  api->PostEventLoopCallback(api->GetEventLoop(), OnYieldPostUnblock, ctx);
  api->CoroBlock(api, ctx);
  return api->MakeVoid();
}

// kw(a, b, c) — registered via RegisterFunctionN to enable keyword args.
// Returns a string describing which parameters were provided (Void marks
// absent optional params delivered by the VM).
static LangSlot NativeKw(LangModuleApi *api, LangSlot *args, int argc) {
  (void)argc;
  const char *a = (argc > 0 && args[0].type == LANG_SLOT_INT) ? "int" : "void";
  const char *b = (argc > 1 && args[1].type == LANG_SLOT_STRING) ? "str" : "void";
  const char *c = (argc > 2 && args[2].type == LANG_SLOT_BOOL) ? "bool" : "void";
  char buf[64];
  snprintf(buf, sizeof(buf), "a=%s,b=%s,c=%s", a, b, c);
  return api->MakeString(buf);
}

// kw_yield(x) — yields (CoroBlock), then returns "yield:<x>" on resume.
// Tests the keyword-arg coroutine yield path (InstDoCallKw + CoroBlock), which
// must restore the operand stack for re-dispatch after yielding.
struct KwYieldCtx {
  LangModuleApi *api;
  void *coro;
  char x[64];
};

static void OnKwYieldUnblock(void *ctx) {
  auto *data = static_cast<KwYieldCtx *>(ctx);
  data->api->CoroUnblock(data->api, data->coro, data);
  if (data->api->StopEventLoop != nullptr) {
    data->api->StopEventLoop(data->api->GetEventLoop());
  }
}

static LangSlot NativeKwYield(LangModuleApi *api, LangSlot *args, int argc) {
  (void)argc;
  if (api->resumeContext != nullptr) {
    auto *ctx = static_cast<KwYieldCtx *>(api->resumeContext);
    char buf[96];
    snprintf(buf, sizeof(buf), "yield:%s", ctx->x);
    LangSlot result = api->MakeString(buf);
    delete ctx;
    return result;
  }
  auto *ctx = new KwYieldCtx{api, api->heapFrame, ""};
  if (argc > 0 && args[0].type == LANG_SLOT_STRING) {
    snprintf(ctx->x, sizeof(ctx->x), "%s", args[0].value.strVal);
  }
  api->PostEventLoopCallback(api->GetEventLoop(), OnKwYieldUnblock, ctx);
  api->CoroBlock(api, ctx);
  return api->MakeVoid();
}

// call_func(func, ...) — calls an A-Lang function (args[0]) with remaining
// args. Tests the CallFunction API.
static LangSlot NativeCallFunc(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_FUNCTION) {
    return api->MakeVoid();
  }
  LangSlot func = api->MakeFunction(api, args[0]);
  LangSlot *callArgs = (argc > 1) ? &args[1] : nullptr;
  int callArgc = (argc > 1) ? (argc - 1) : 0;
  LangSlot result = api->CallFunction(api, func, callArgs, callArgc);
  api->FreeFunction(api, func);
  return result;
}

static LangSlot s_savedFunction = {};

// save_func(func) — retain a function reference beyond the native call.
static LangSlot NativeSaveFunc(LangModuleApi *api, LangSlot *args, int argc) {
  if (s_savedFunction.type == LANG_SLOT_FUNCTION) {
    api->FreeFunction(api, s_savedFunction);
  }
  if (argc < 1 || args[0].type != LANG_SLOT_FUNCTION) {
    s_savedFunction.type = LANG_SLOT_VOID;
    return api->MakeVoid();
  }
  s_savedFunction = api->MakeFunction(api, args[0]);
  return api->MakeVoid();
}

// call_saved(x) — call the function retained by save_func.
static LangSlot NativeCallSaved(LangModuleApi *api, LangSlot *args, int argc) {
  if (s_savedFunction.type != LANG_SLOT_FUNCTION) {
    return api->MakeVoid();
  }
  return api->CallFunction(api, s_savedFunction, args, argc);
}

// make_obj_42() — creates a simple object with value=42. Used with call_func.
static LangSlot NativeMakeObj42(LangModuleApi *api, LangSlot *args, int argc) {
  (void)args;
  (void)argc;
  LangSlot obj = api->MakeObject(api);
  api->SetAttr(api, obj.value.objVal, "value", api->MakeInt(42));
  return obj;
}

// ---------- GC/RC ownership regression helpers ----------

// make_finalizing_pair() — creates two objects A, B with A.ref = B.
// Registers __finalize on A (native func) that clears A's "ref" slot.
// This tests that GC sweep pins refcounts before calling finalizers:
// without pinning, clearing A.ref would GcUnref(B) while B is still
// in toFree, triggering recursive FreeObject (use-after-free).
static LangSlot NativeMakeFinalizingPair(LangModuleApi *api, LangSlot *args, int argc) {
  (void)args;
  (void)argc;
  LangSlot aSlot = api->MakeObject(api);
  LangSlot bSlot = api->MakeObject(api);
  api->SetAttr(api, aSlot.value.objVal, "value", api->MakeInt(1));
  api->SetAttr(api, bSlot.value.objVal, "value", api->MakeInt(2));
  api->SetAttr(api, aSlot.value.objVal, "ref", bSlot);
  // __finalize is a native function that clears A's "ref" slot.
  // When called during GC sweep, this drops B's refcount; with the pin
  // fix, B stays alive (refcount pinned). Without it, B is freed
  // recursively and the subsequent ClearChildSlots/FreeObject crashes.
  static LangNativeFunc finalizeFunc = [](LangModuleApi *api, LangSlot *args, int argc) -> LangSlot {
    (void)args;
    (void)argc;
    void *obj = api->namespaceObj;
    if (obj != nullptr) {
      LangSlot v;
      v.type = LANG_SLOT_VOID;
      api->SetAttr(api, obj, "ref", v);
    }
    return api->MakeVoid();
  };
  api->RegisterObjectMethod(api, aSlot.value.objVal, "__finalize",
                            (LangNativeFunc)finalizeFunc, 0);
  LangSlot result = api->MakeList(api);
  api->ListAppend(api, &result, aSlot);
  api->ListAppend(api, &result, bSlot);
  return result;
}

// set_debug_cb(func) — sets func as the VM debug callback.
// The debug callback holds a CallableExt with upvalues; on VM destroy,
// debugCallback_ must be cleared before upvaluePool_.Clear() to avoid UAF.
static LangSlot NativeSetDebugCb(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc >= 1) {
    api->SetDebugCallback(api, args[0]);
  }
  return api->MakeVoid();
}

// get_debug_cb() — returns current debug callback.
static LangSlot NativeGetDebugCb(LangModuleApi *api, LangSlot *args, int argc) {
  (void)args;
  (void)argc;
  return api->GetDebugCallback(api);
}

AL_API int LangModuleInit(LangModuleApi *api) {
  api->RegisterFunction(api, "add", (LangNativeFunc)NativeAdd, 2);
  api->RegisterFunction(api, "greet", (LangNativeFunc)NativeGreet, 1);
  api->RegisterFunction(api, "MakeList", (LangNativeFunc)NativeMakeList, 0);
  // Extended GC test functions
  api->RegisterFunction(api, "make_object", (LangNativeFunc)NativeMakeObject, 0);
  api->RegisterFunction(api, "make_big_list", (LangNativeFunc)NativeMakeBigList, 1);
  api->RegisterFunction(api, "make_big_string", (LangNativeFunc)NativeMakeBigString, 1);
  api->RegisterFunction(api, "make_dict", (LangNativeFunc)NativeMakeDict, 1);
  api->RegisterFunction(api, "make_set", (LangNativeFunc)NativeMakeSet, 1);
  api->RegisterFunction(api, "return_arg", (LangNativeFunc)NativeReturnArg, -1);
  api->RegisterFunction(api, "return_arg_as_object", (LangNativeFunc)NativeReturnArgAsObject, 1);
  api->RegisterFunction(api, "return_bytes", (LangNativeFunc)NativeReturnBytes, 1);
  api->RegisterFunction(api, "make_linked_obj", (LangNativeFunc)NativeMakeLinkedObject, 1);
  api->RegisterFunction(api, "make_temp_objs", (LangNativeFunc)NativeMakeTempObjects, 1);
  api->RegisterFunction(api, "yield_make_object", (LangNativeFunc)NativeYieldMakeObject, 0);
  api->RegisterFunction(api, "call_func", (LangNativeFunc)NativeCallFunc, -1);
  api->RegisterFunction(api, "save_func", (LangNativeFunc)NativeSaveFunc, 1);
  api->RegisterFunction(api, "call_saved", (LangNativeFunc)NativeCallSaved, -1);
  api->RegisterFunction(api, "make_obj_42", (LangNativeFunc)NativeMakeObj42, 0);
  static const char *kwArgNames[] = {"a", "b", "c"};
  api->RegisterFunctionN(api, "kw", (LangNativeFunc)NativeKw, 3, kwArgNames);
  static const char *kwYieldArgNames[] = {"x"};
  api->RegisterFunctionN(api, "kw_yield", (LangNativeFunc)NativeKwYield, 1, kwYieldArgNames);
  // GC/RC ownership regression helpers
  api->RegisterFunction(api, "make_finalizing_pair", (LangNativeFunc)NativeMakeFinalizingPair, 0);
  api->RegisterFunction(api, "set_debug_cb", (LangNativeFunc)NativeSetDebugCb, 1);
  api->RegisterFunction(api, "get_debug_cb", (LangNativeFunc)NativeGetDebugCb, 0);
  return 0;
}
