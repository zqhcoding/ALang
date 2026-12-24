/**
 * Test native module for ALang.
 * Exports functions for basic testing and GC/native-API memory validation.
 */
#include <cstdio>
#include <vector>
#include "lang_module.h"
#include <cstdlib>
#include <cstring>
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
static LangSlot NewFn(LangModuleApi *api, LangNativeFunc func, void *data, int argCount, const char *const *argNames) {
  LangSlot out = api->MakeVoid(api);
  LangFunctionReg reg = LANG_FUNC("", func, data, argCount, argNames);
  if (api->NewFunction(api, &reg, &out) != LANG_OK) {
    return api->MakeVoid(api);
  }
  return out;
}
// NUL-terminated literal or buffer to a length-carried string slot.
static LangSlot MkStr(LangModuleApi *api, const char *s) { return api->MakeString(api, s, strlen(s)); }
static LangSlot NativeAdd(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc != 2) {
    return api->MakeVoid(api);
  }
  int64_t a = (argc > 0 && args[0].type == LANG_SLOT_INT) ? args[0].value.intVal : 0;
  int64_t b = (argc > 1 && args[1].type == LANG_SLOT_INT) ? args[1].value.intVal : 0;
  return api->MakeInt(api, a + b);
}
static LangSlot NativeGreet(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc != 1) {
    return MkStr(api, "Hello, stranger!");
  }
  const char *name = (args[0].type == LANG_SLOT_STRING) ? args[0].value.strVal : "stranger";
  char buf[256];
  snprintf(buf, sizeof(buf), "Hello, %s!", name);
  return MkStr(api, buf);
}
static LangSlot NativeMakeList(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  LangSlot list = api->NewContainer(api, LANG_CONTAINER_LIST);
  api->Set(api, list, api->MakeVoid(api), api->MakeInt(api, 1), LANG_SET_APPEND);
  api->Set(api, list, api->MakeVoid(api), api->MakeInt(api, 2), LANG_SET_APPEND);
  api->Set(api, list, api->MakeVoid(api), api->MakeInt(api, 3), LANG_SET_APPEND);
  return list;
}
// make_object() -- creates a plain object and returns it
static LangSlot NativeMakeObject(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)args;
  (void)argc;
  LangSlot obj = api->NewContainer(api, LANG_CONTAINER_NONE);
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "value", strlen("value")), api->MakeInt(api, 42),
           LANG_SET_PUT);
  return obj;
}
// make_iter(n) -- returns a lazy iterator yielding 0..n-1 via the
// NewIterator module_api entry (callback-driven generator).
struct NativeIterCtx {
  int64_t cur;
  int64_t end;
};
// Global counter of NativeIterCtx constructions and destroys: the .al test
// asserts destroyed == created after GC churn, proving NewIterator's
// destroy callback fires exactly once per iterator (no leak, no double-free).
static int64_t g_iterCreated = 0;
static int64_t g_iterDestroyed = 0;
static bool NativeIterNext(LangModuleApi *api, void *userCtx, LangSlot *out) {
  auto *c = static_cast<NativeIterCtx *>(userCtx);
  if (c->cur >= c->end) {
    return false;
  }
  out->type = LANG_SLOT_INT;
  out->value.intVal = c->cur;
  ++c->cur;
  return true;
}
static void NativeIterDestroy(LangModuleApi *, void *userCtx) {
  free(static_cast<NativeIterCtx *>(userCtx));
  ++g_iterDestroyed;
}
static LangSlot NativeMakeIter(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_INT) {
    return api->MakeVoid(api);
  }
  auto *c = static_cast<NativeIterCtx *>(malloc(sizeof(NativeIterCtx)));
  c->cur = 0;
  c->end = args[0].value.intVal;
  ++g_iterCreated;
  return api->NewIterator(api, c, NativeIterNext, NativeIterDestroy);
}
// iter_created() / iter_destroyed() -- expose the counters above so the .al
// test can assert destroy ran exactly once per created iterator.
static LangSlot NativeIterCreated(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)api;
  (void)args;
  (void)argc;
  return api->MakeInt(api, g_iterCreated);
}
static LangSlot NativeIterDestroyed(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)api;
  (void)args;
  (void)argc;
  return api->MakeInt(api, g_iterDestroyed);
}
// make_big_list(n) -- creates a list with n elements (GC/memory test)
static LangSlot NativeMakeBigList(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  int64_t n = (argc > 0 && args[0].type == LANG_SLOT_INT) ? args[0].value.intVal : 10;
  LangSlot list = api->NewContainer(api, LANG_CONTAINER_LIST);
  for (int64_t i = 0; i < n; ++i) {
    api->Set(api, list, api->MakeVoid(api), api->MakeInt(api, i), LANG_SET_APPEND);
  }
  return list;
}
// make_big_string(n) -- creates a string of length n (string RC test)
static LangSlot NativeMakeBigString(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  int64_t n = (argc > 0 && args[0].type == LANG_SLOT_INT) ? args[0].value.intVal : 10;
  char *buf = (char *)malloc((size_t)(n + 1));
  if (buf == nullptr) {
    return api->MakeString(api, "", 0);
  }
  memset(buf, 'x', (size_t)n);
  buf[n] = '\0';
  LangSlot result = MkStr(api, buf);
  free(buf);
  return result;
}
// make_dict_n(n) -- creates a dict with n entries (dict RC test)
static LangSlot NativeMakeDict(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  int64_t n = (argc > 0 && args[0].type == LANG_SLOT_INT) ? args[0].value.intVal : 5;
  LangSlot dict = api->NewContainer(api, LANG_CONTAINER_DICT);
  for (int64_t i = 0; i < n; ++i) {
    char key[32];
    snprintf(key, sizeof(key), "k%lld", (long long)i);
    api->Set(api, dict, MkStr(api, key), api->MakeInt(api, i * 10), LANG_SET_PUT);
  }
  return dict;
}
// make_set_n(n) -- creates a set with n members (set RC test)
static LangSlot NativeMakeSet(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  int64_t n = (argc > 0 && args[0].type == LANG_SLOT_INT) ? args[0].value.intVal : 5;
  LangSlot set = api->NewContainer(api, LANG_CONTAINER_SET);
  for (int64_t i = 0; i < n; ++i) {
    api->Set(api, set, api->MakeInt(api, i), api->MakeInt(api, i), LANG_SET_PUT);
  }
  return set;
}
// return_arg(idx) -- returns a copy of the argument at position idx
static LangSlot NativeReturnArg(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  int64_t idx = (argc > 0 && args[0].type == LANG_SLOT_INT) ? args[0].value.intVal : 0;
  if (idx >= 0 && idx < (int64_t)argc) {
    LangSlot src = args[(size_t)idx];
    if (src.type == LANG_SLOT_STRING) {
      return MkStr(api, src.value.strVal);
    }
    if (src.type == LANG_SLOT_INT) {
      return api->MakeInt(api, src.value.intVal);
    }
    if (src.type == LANG_SLOT_FLOAT) {
      return api->MakeFloat(api, src.value.floatVal);
    }
    if (src.type == LANG_SLOT_BOOL) {
      return api->MakeBool(api, src.value.boolVal);
    }
    if (src.type == LANG_SLOT_OBJECT) {
      // Create a new object and copy .value attribute as a demonstration
      LangSlot obj = api->NewContainer(api, LANG_CONTAINER_NONE);
      LangSlot val = api->Get(api, LangSlotObject(src.value.ptrVal), api->MakeString(api, "value", strlen("value")),
                              LANG_READ_HAND_OUT);
      if (val.type != LANG_SLOT_VOID) {
        api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "value", strlen("value")), val,
                 LANG_SET_PUT);
      }
      return obj;
    }
  }
  return api->MakeVoid(api);
}
// return_arg_as_object(obj) -- returns the same object arg (defensive test:
// must bypass ApiMakeObject to test VM's defense against over-GcUnref).
// VM should handle this correctly via pointer comparison.
static LangSlot NativeReturnArgAsObject(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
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
  result.value.ptrVal = args[0].value.ptrVal;
  return result;
}
// return_bytes(bytes) -- returns the exact LangSlot payload supplied by the VM.
// This exercises the native argument cleanup path for byte buffers.
static LangSlot NativeReturnBytes(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)api;
  if (argc < 1 || args[0].type != LANG_SLOT_BYTES) {
    LangSlot result;
    result.type = LANG_SLOT_VOID;
    return result;
  }
  return args[0];
}
// make_linked_obj(obj) -- creates a new object, links args[0] as .ref, returns new object.
static LangSlot NativeMakeLinkedObject(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  LangSlot obj = api->NewContainer(api, LANG_CONTAINER_NONE);
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "value", strlen("value")), api->MakeInt(api, 99),
           LANG_SET_PUT);
  if (argc > 0 && args[0].type == LANG_SLOT_OBJECT) {
    api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "ref", strlen("ref")), args[0], LANG_SET_PUT);
  }
  return obj;
}
// make_temp_obj(count) -- creates 'count' temporary objects internally but
// returns only a list of integers. Tests that temp objects' GcRef from
// ApiMakeObject don't leak permanently (GC sweep recovers them).
static LangSlot NativeMakeTempObjects(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  int64_t count = (argc > 0 && args[0].type == LANG_SLOT_INT) ? args[0].value.intVal : 10;
  for (int64_t i = 0; i < count; ++i) {
    LangSlot tmp = api->NewContainer(api, LANG_CONTAINER_NONE);
    api->Set(api, LangSlotObject(tmp.value.ptrVal), api->MakeString(api, "n", strlen("n")), api->MakeInt(api, i),
             LANG_SET_PUT);
    // tmp goes out of scope -- GcRef from ApiMakeObject leaks until next GC sweep
  }
  return api->MakeInt(api, count);
}
// yield_make_object() -- yields (CoroBlock), then creates and returns an object
// on resume. Tests the coroutine yield path in InstDoCall for object-returning
// native functions. Uses a zero-delay timer to unblock.
struct YieldObjCtx {
  void *coro;
};
static void OnYieldPostUnblock(LangModuleApi *api, void *ctx) {
  auto *data = static_cast<YieldObjCtx *>(ctx);
  LangWakeOpts wakeOpts{};
  wakeOpts.structSize = sizeof(LangWakeOpts);
  wakeOpts.frame = data->coro;
  wakeOpts.ioContext = data;
  int delivered = LANG_WAKE_REJECTED;
  api->coro->Wake(api, &wakeOpts, &delivered);
  api->loop->Stop(api);
}
static LangSlot NativeYieldMakeObject(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)args;
  (void)argc;
  // Second call (resume): return the created object
  if (api->coro->ResumeContext(api) != nullptr) {
    auto *ctx = static_cast<YieldObjCtx *>(api->coro->ResumeContext(api));
    LangSlot obj = api->NewContainer(api, LANG_CONTAINER_NONE);
    api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "value", strlen("value")),
             api->MakeInt(api, 42), LANG_SET_PUT);
    delete ctx;
    return obj;
  }
  // First call: schedule unblock via posted callback (processed by
  // the loop's non-blocking RunOnce, no timer needed) and yield.
  auto *ctx = new YieldObjCtx{api->coro->Frame(api)};
  api->loop->Post(api, OnYieldPostUnblock, ctx);
  {
    LangParkOpts parkOpts{};
    parkOpts.structSize = sizeof(LangParkOpts);
    parkOpts.ioContext = ctx;
    int resumed = LANG_RESUMED;
    if (api->coro->Park(api, &parkOpts, &resumed) != LANG_OK) {
      return api->MakeVoid(api);
    }
  }
  return api->MakeVoid(api);
}
// kw(a, b, c) -- registered with parameter names to enable keyword args.
// Returns a string describing which parameters were provided (Void marks
// absent optional params delivered by the VM).
static LangSlot NativeKw(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)argc;
  const char *a = (argc > 0 && args[0].type == LANG_SLOT_INT) ? "int" : "void";
  const char *b = (argc > 1 && args[1].type == LANG_SLOT_STRING) ? "str" : "void";
  const char *c = (argc > 2 && args[2].type == LANG_SLOT_BOOL) ? "bool" : "void";
  char buf[64];
  snprintf(buf, sizeof(buf), "a=%s,b=%s,c=%s", a, b, c);
  return MkStr(api, buf);
}
// kw_yield(x) -- yields (CoroBlock), then returns "yield:<x>" on resume.
// Tests the keyword-arg coroutine yield path (InstDoCallKw + CoroBlock), which
// must restore the operand stack for re-dispatch after yielding.
struct KwYieldCtx {
  void *coro;
  char x[64];
};
static void OnKwYieldUnblock(LangModuleApi *api, void *ctx) {
  auto *data = static_cast<KwYieldCtx *>(ctx);
  LangWakeOpts wakeOpts{};
  wakeOpts.structSize = sizeof(LangWakeOpts);
  wakeOpts.frame = data->coro;
  wakeOpts.ioContext = data;
  int delivered = LANG_WAKE_REJECTED;
  api->coro->Wake(api, &wakeOpts, &delivered);
  api->loop->Stop(api);
}
static LangSlot NativeKwYield(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)argc;
  if (api->coro->ResumeContext(api) != nullptr) {
    auto *ctx = static_cast<KwYieldCtx *>(api->coro->ResumeContext(api));
    char buf[96];
    snprintf(buf, sizeof(buf), "yield:%s", ctx->x);
    LangSlot result = MkStr(api, buf);
    delete ctx;
    return result;
  }
  auto *ctx = new KwYieldCtx{api->coro->Frame(api), ""};
  if (argc > 0 && args[0].type == LANG_SLOT_STRING) {
    snprintf(ctx->x, sizeof(ctx->x), "%s", args[0].value.strVal);
  }
  api->loop->Post(api, OnKwYieldUnblock, ctx);
  {
    LangParkOpts parkOpts{};
    parkOpts.structSize = sizeof(LangParkOpts);
    parkOpts.ioContext = ctx;
    int resumed = LANG_RESUMED;
    if (api->coro->Park(api, &parkOpts, &resumed) != LANG_OK) {
      return api->MakeVoid(api);
    }
  }
  return api->MakeVoid(api);
}
// call_func(func, ...) -- calls an ALang function (args[0]) with remaining
// args. Tests the Call API.
static LangSlot NativeCallFunc(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_FUNCTION) {
    return api->MakeVoid(api);
  }
  LangSlot func{};
  api->Retain(api, args[0], &func);
  // Call takes its own references (borrow model); args is read-only at the
  // native boundary, so hand the call a shallow copy (the freed-set guard
  // keeps shared payloads single-release).
  std::vector<LangSlot> callArgs(args + 1, args + argc);
  int callArgc = (argc > 1) ? (argc - 1) : 0;
  LangSlot result = api->MakeVoid(api);
  api->Call(api, func, callArgs.data(), callArgc, &result);
  api->Release(api, func);
  return result;
}
static LangSlot s_savedFunction = {};
// save_func(func) -- retain a function reference beyond the native call.
static LangSlot NativeSaveFunc(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (s_savedFunction.type == LANG_SLOT_FUNCTION) {
    api->Release(api, s_savedFunction);
  }
  if (argc < 1 || args[0].type != LANG_SLOT_FUNCTION) {
    s_savedFunction.type = LANG_SLOT_VOID;
    return api->MakeVoid(api);
  }
  s_savedFunction = LangSlot{};
  api->Retain(api, args[0], &s_savedFunction);
  return api->MakeVoid(api);
}
// call_saved(x) -- call the function retained by save_func.
static LangSlot NativeCallSaved(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (s_savedFunction.type != LANG_SLOT_FUNCTION) {
    return api->MakeVoid(api);
  }
  LangSlot result = api->MakeVoid(api);
  api->Call(api, s_savedFunction, args, argc, &result);
  return result;
}
// make_obj_42() -- creates a simple object with value=42. Used with call_func.
static LangSlot NativeMakeObj42(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)args;
  (void)argc;
  LangSlot obj = api->NewContainer(api, LANG_CONTAINER_NONE);
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "value", strlen("value")), api->MakeInt(api, 42),
           LANG_SET_PUT);
  return obj;
}
// ---------- GC/RC ownership regression helpers ----------
// make_finalizing_pair() -- creates two objects A, B with A.ref = B.
// Registers __finalize on A (native func) that clears A's "ref" slot.
// This tests that GC sweep pins refcounts before calling finalizers:
// without pinning, clearing A.ref would GcUnref(B) while B is still
// in toFree, triggering recursive FreeObject (use-after-free).
static LangSlot NativeMakeFinalizingPair(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)args;
  (void)argc;
  LangSlot aSlot = api->NewContainer(api, LANG_CONTAINER_NONE);
  LangSlot bSlot = api->NewContainer(api, LANG_CONTAINER_NONE);
  api->Set(api, LangSlotObject(aSlot.value.ptrVal), api->MakeString(api, "value", strlen("value")),
           api->MakeInt(api, 1), LANG_SET_PUT);
  api->Set(api, LangSlotObject(bSlot.value.ptrVal), api->MakeString(api, "value", strlen("value")),
           api->MakeInt(api, 2), LANG_SET_PUT);
  api->Set(api, LangSlotObject(aSlot.value.ptrVal), api->MakeString(api, "ref", strlen("ref")), bSlot, LANG_SET_PUT);
  // __finalize is a native function that clears A's "ref" slot.
  // When called during GC sweep, this drops B's refcount; with the pin
  // fix, B stays alive (refcount pinned). Without it, B is freed
  // recursively and the subsequent ClearChildSlots/FreeObject crashes.
  static LangNativeFunc finalizeFunc = [](LangModuleApi *api, void *data, const LangSlot *args, int argc) -> LangSlot {
    (void)args;
    (void)argc;
    LangSlot objSlot = api->Receiver(api);
    void *obj = LangSlotPtr(&objSlot);
    if (obj != nullptr) {
      LangSlot v;
      v.type = LANG_SLOT_VOID;
      api->Set(api, LangSlotObject(obj), api->MakeString(api, "ref", strlen("ref")), v, LANG_SET_PUT);
    }
    return api->MakeVoid(api);
  };
  api->Set(api, LangSlotObject(aSlot.value.ptrVal), api->MakeString(api, "__finalize", strlen("__finalize")),
           NewFn(api, (LangNativeFunc)finalizeFunc, nullptr, 0, nullptr), LANG_SET_PUT);
  LangSlot result = api->NewContainer(api, LANG_CONTAINER_LIST);
  api->Set(api, result, api->MakeVoid(api), aSlot, LANG_SET_APPEND);
  api->Set(api, result, api->MakeVoid(api), bSlot, LANG_SET_APPEND);
  return result;
}
// ---------- native __finalize resurrection contract ----------
// Borrowed pointer to the holder object the script keeps alive; the
// resurrecting finalizer stores the dying object into it via Set.
static void *g_resurrectHolder = nullptr;
// make_resurrect_obj() -- creates an object O (value=7) whose native
// __finalize retains O itself (Retain: refcount recovers past zero) and stores O
// into a holder object. Returns the holder; the script drops O immediately.
// The resurrection must cancel the destroy: holder.resurrected.value must
// read 7 afterwards.
static LangSlot NativeResurrectFinalize(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)args;
  (void)argc;
  LangSlot selfSlot = api->Receiver(api);
  void *self = LangSlotPtr(&selfSlot);
  if (self != nullptr && g_resurrectHolder != nullptr) {
    LangSlot ranSlot;
    ranSlot.type = LANG_SLOT_INT;
    ranSlot.value.intVal = 1;
    ranSlot.strLen = 0;
    api->Set(api, LangSlotObject(g_resurrectHolder), api->MakeString(api, "finalized", strlen("finalized")), ranSlot,
             LANG_SET_PUT);
    LangSlot selfSlot;
    selfSlot.type = LANG_SLOT_OBJECT;
    selfSlot.value.ptrVal = self;
    selfSlot.strLen = 0;
    api->Retain(api, selfSlot, nullptr);
    api->Set(api, LangSlotObject(g_resurrectHolder), api->MakeString(api, "resurrected", strlen("resurrected")),
             selfSlot, LANG_SET_PUT);
  }
  return api->MakeVoid(api);
}
// release_resurrected(obj) -- releases the retainer unit the resurrecting
// finalizer took on obj (the module side owns that unit; the script hands
// it back through this helper once it no longer stores the object).
static LangSlot NativeReleaseResurrected(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_OBJECT || args[0].value.ptrVal == nullptr) {
    return api->MakeVoid(api);
  }
  api->Release(api, args[0]);
  return api->MakeVoid(api);
}
// make_selfstore_obj() -- creates an object O (value=9) whose native
// __finalize stores O into ITSELF (a Set self-reference) and into
// the holder. Each stored attribute slot owns a real reference, so the
// refcount recovers past zero and the destroy is cancelled: the object
// resurrects and stays callable through holder.resurrected. The script
// releases it by clearing holder.resurrected and the self-referencing
// selfref attribute; the finalizer still runs exactly once per lifetime.
static LangSlot NativeSelfStoreFinalize(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)args;
  (void)argc;
  LangSlot selfSlot = api->Receiver(api);
  void *self = LangSlotPtr(&selfSlot);
  if (self != nullptr) {
    LangSlot selfSlot;
    selfSlot.type = LANG_SLOT_OBJECT;
    selfSlot.value.ptrVal = self;
    selfSlot.strLen = 0;
    api->Set(api, LangSlotObject(self), api->MakeString(api, "selfref", strlen("selfref")), selfSlot, LANG_SET_PUT);
    if (g_resurrectHolder != nullptr) {
      LangSlot holderSlot;
      holderSlot.type = LANG_SLOT_OBJECT;
      holderSlot.value.ptrVal = self;
      holderSlot.strLen = 0;
      api->Set(api, LangSlotObject(g_resurrectHolder), api->MakeString(api, "resurrected", strlen("resurrected")),
               holderSlot, LANG_SET_PUT);
    }
  }
  return api->MakeVoid(api);
}
static LangSlot NativeMakeSelfStoreObj(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)args;
  (void)argc;
  LangSlot holder = api->NewContainer(api, LANG_CONTAINER_NONE);
  g_resurrectHolder = holder.value.ptrVal;
  LangSlot o = api->NewContainer(api, LANG_CONTAINER_NONE);
  api->Set(api, LangSlotObject(o.value.ptrVal), api->MakeString(api, "value", strlen("value")), api->MakeInt(api, 9),
           LANG_SET_PUT);
  api->Set(api, LangSlotObject(o.value.ptrVal), api->MakeString(api, "__finalize", strlen("__finalize")),
           NewFn(api, (LangNativeFunc)NativeSelfStoreFinalize, nullptr, 0, nullptr), LANG_SET_PUT);
  // Park the object under the holder's "obj" attr (the consuming Set store
  // hands the creation pin to the attr slot): the script drops holder.obj
  // and the destroy cascade reaches the finalizer while the holder is alive.
  api->Set(api, LangSlotObject(holder.value.ptrVal), api->MakeString(api, "obj", strlen("obj")), o, LANG_SET_PUT);
  return holder;
}
// Namespace-obj restore contract: a native METHOD call must not leave its
// receiver in the api struct. g_moduleNamespace records the module's own
// namespace at init; a later namespace-level call must see exactly that
// value, never a temporary receiver (which the script may have dropped).
static void *g_moduleNamespace = nullptr;
static LangSlot NativeMakePeekObj(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)args;
  (void)argc;
  LangSlot holder = api->NewContainer(api, LANG_CONTAINER_NONE);
  LangSlot o = api->NewContainer(api, LANG_CONTAINER_NONE);
  api->Set(api, LangSlotObject(o.value.ptrVal), api->MakeString(api, "value", strlen("value")), api->MakeInt(api, 13),
           LANG_SET_PUT);
  static LangNativeFunc peekNs = [](LangModuleApi *api2, void *data2, const LangSlot *args2, int argc2) -> LangSlot {
    (void)data2;
    (void)args2;
    (void)argc2;
    return api2->MakeVoid(api2);
  };
  api->Set(api, LangSlotObject(o.value.ptrVal), api->MakeString(api, "peekNs", strlen("peekNs")),
           NewFn(api, peekNs, nullptr, 0, nullptr), LANG_SET_PUT);
  api->Set(api, LangSlotObject(holder.value.ptrVal), api->MakeString(api, "obj", strlen("obj")), o, LANG_SET_PUT);
  return holder;
}
static LangSlot NativeNsPeekOk(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)args;
  (void)argc;
  return api->MakeInt(api, LangReceiverPtr(api) == g_moduleNamespace ? 1 : 0);
}
// make_throwing_finalizer_obj() -- creates an object whose native __finalize
// reports a catchable RuntimeError. The finalizer's exception
// must never escape the destroy cascade: the collector reports a diagnostic
// and the script continues, with collection still working afterwards.
static LangSlot NativeThrowingFinalize(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)args;
  (void)argc;
  RaiseErr(api, "RuntimeError", "finalizer exploded");
  return api->MakeVoid(api);
}
static LangSlot NativeMakeThrowingFinalizerObj(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)args;
  (void)argc;
  LangSlot o = api->NewContainer(api, LANG_CONTAINER_NONE);
  api->Set(api, LangSlotObject(o.value.ptrVal), api->MakeString(api, "value", strlen("value")), api->MakeInt(api, 11),
           LANG_SET_PUT);
  api->Set(api, LangSlotObject(o.value.ptrVal), api->MakeString(api, "__finalize", strlen("__finalize")),
           NewFn(api, (LangNativeFunc)NativeThrowingFinalize, nullptr, 0, nullptr), LANG_SET_PUT);
  // Park the object under a wrapper the script can drop (the consuming
  // Set store hands the creation pin to the attr slot).
  LangSlot holder = api->NewContainer(api, LANG_CONTAINER_NONE);
  api->Set(api, LangSlotObject(holder.value.ptrVal), api->MakeString(api, "obj", strlen("obj")), o, LANG_SET_PUT);
  return holder;
}
static LangSlot NativeMakeResurrectObj(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)args;
  (void)argc;
  LangSlot holder = api->NewContainer(api, LANG_CONTAINER_NONE);
  g_resurrectHolder = holder.value.ptrVal;
  LangSlot o = api->NewContainer(api, LANG_CONTAINER_NONE);
  api->Set(api, LangSlotObject(o.value.ptrVal), api->MakeString(api, "value", strlen("value")), api->MakeInt(api, 7),
           LANG_SET_PUT);
  api->Set(api, LangSlotObject(o.value.ptrVal), api->MakeString(api, "__finalize", strlen("__finalize")),
           NewFn(api, (LangNativeFunc)NativeResurrectFinalize, nullptr, 0, nullptr), LANG_SET_PUT);
  // Park the object under the holder's "obj" attr (the consuming Set store
  // hands the creation pin to the attr slot): the script drops holder.obj
  // and the destroy cascade runs the finalizer while the holder is alive.
  api->Set(api, LangSlotObject(holder.value.ptrVal), api->MakeString(api, "obj", strlen("obj")), o, LANG_SET_PUT);
  return holder;
}
// set_debug_cb(func) -- sets func as the VM debug callback.
// The debug callback holds a CallableExt with upvalues; on VM destroy,
// debugCallback_ must be cleared before upvaluePool_.Clear() to avoid UAF.
static LangSlot NativeSetDebugCb(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc >= 1) {
    api->debug->SetDebugCallback(api, args[0]);
  }
  return api->MakeVoid(api);
}
// get_debug_cb() -- returns current debug callback.
static LangSlot NativeGetDebugCb(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)args;
  (void)argc;
  return api->debug->GetDebugCallback(api);
}
// ---------- Call borrow-model regression helpers ----------
//
// These exercise the borrow-model contract: a Call result is a call-scope
// borrow (the handout pin releases with the module's call-end sweep), and
// Retain/Release add and drop real module-owned references for values the
// module keeps longer.
// call_and_churn(func) -- calls an ALang function returning an object,
// then churns GC by creating many temporary objects WITHOUT calling
// Retain, then reads the result's "value" attribute while still inside the
// native call. Verifies that the call-scope handout keeps the result alive
// across GC sweeps within the call. Returns the int attribute on success,
// -1 on failure (wrong arg type, no object returned, or attr missing).
static LangSlot NativeCallAndChurn(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_FUNCTION) {
    return api->MakeInt(api, -1);
  }
  // Pass args[0] directly: Call only reads the ref's fields during the
  // nested run, and the scope sweep releases the handout after we return.
  LangSlot result = api->MakeVoid(api);
  api->Call(api, args[0], nullptr, 0, &result);
  if (result.type != LANG_SLOT_OBJECT) {
    return api->MakeInt(api, -1);
  }
  // Churn: create many temporary objects, triggering GC sweeps. If the
  // scope handout's trace protection is broken, result.value.ptrVal would
  // be freed by SweepPhase (refcount=1 doesn't protect non-string/bytes).
  for (int i = 0; i < 100; ++i) {
    LangSlot tmp = api->NewContainer(api, LANG_CONTAINER_NONE);
    api->Set(api, LangSlotObject(tmp.value.ptrVal), api->MakeString(api, "n", strlen("n")), api->MakeInt(api, i),
             LANG_SET_PUT);
    // tmp goes out of scope; its GcRef is reclaimed by next GC sweep.
  }
  // Read the result's attribute -- UAF if the scope handout is broken.
  LangSlot val = api->Get(api, LangSlotObject(result.value.ptrVal), api->MakeString(api, "value", strlen("value")),
                          LANG_READ_HAND_OUT);
  if (val.type == LANG_SLOT_INT) {
    return val;
  }
  return api->MakeInt(api, -1);
}
// call_retain_release(func) -- calls an ALang function returning an object,
// then Retains it (a real module-owned reference under the borrow model)
// and Releases it balanced. Verifies the keep-alive pattern works without
// crash or leak. Returns 1 on success, 0 on wrong arg type.
static LangSlot NativeCallRetainRelease(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_FUNCTION) {
    return api->MakeInt(api, 0);
  }
  LangSlot result = api->MakeVoid(api);
  api->Call(api, args[0], nullptr, 0, &result);
  if (result.type != LANG_SLOT_OBJECT) {
    return api->MakeInt(api, 0);
  }
  LangSlot retained{};
  api->Retain(api, result, &retained);
  api->Release(api, retained);
  return api->MakeInt(api, 1);
}
// call_make_churn_release(func, churn_n) -- calls an ALang function returning
// an object, Retains it (a real reference), churns GC churn_n times
// (triggering sweeps), reads the attribute, then Releases. Combines both
// regression scenarios: scope protection during churn (must survive) and
// balanced Retain/Release (must not double-free or leak).
// Returns 1 on success, 0 on wrong arg type.
static LangSlot NativeCallMakeChurnRelease(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_FUNCTION) {
    return api->MakeInt(api, 0);
  }
  int64_t churnN = (argc > 1 && args[1].type == LANG_SLOT_INT) ? args[1].value.intVal : 50;
  LangSlot result = api->MakeVoid(api);
  api->Call(api, args[0], nullptr, 0, &result);
  if (result.type != LANG_SLOT_OBJECT) {
    return api->MakeInt(api, 0);
  }
  // Retain adds a real module-owned reference; the object now has two
  // (the call-scope handout plus this one).
  LangSlot retained{};
  api->Retain(api, result, &retained);
  // Churn: trigger GC sweeps. Object must survive via both references.
  for (int64_t i = 0; i < churnN; ++i) {
    LangSlot tmp = api->NewContainer(api, LANG_CONTAINER_NONE);
    api->Set(api, LangSlotObject(tmp.value.ptrVal), api->MakeString(api, "n", strlen("n")), api->MakeInt(api, (int)i),
             LANG_SET_PUT);
  }
  // Verify the object's attribute is intact (would be UAF or garbage if
  // the retain didn't protect it).
  LangSlot val = api->Get(api, LangSlotObject(result.value.ptrVal), api->MakeString(api, "value", strlen("value")),
                          LANG_READ_HAND_OUT);
  if (val.type != LANG_SLOT_INT || val.value.intVal != 42) {
    api->Release(api, retained);
    return api->MakeInt(api, 0);
  }
  // Release drops the module-owned reference; the scope handout releases
  // with the call-end sweep.
  api->Release(api, retained);
  return api->MakeInt(api, 1);
}
static const char *const kNativeKwArgNames[] = {"a", "b", "c"};
static const char *const kNativeKwYieldArgNames[] = {"x"};
static const LangFunctionReg kTestNativeModFunctions[] = {
  LANG_FUNC("add", (LangNativeFunc)NativeAdd, nullptr, 2, nullptr),
  LANG_FUNC("greet", (LangNativeFunc)NativeGreet, nullptr, 1, nullptr),
  LANG_FUNC("MakeList", (LangNativeFunc)NativeMakeList, nullptr, 0, nullptr),
  // Extended GC test functions
  LANG_FUNC("make_object", (LangNativeFunc)NativeMakeObject, nullptr, 0, nullptr),
  LANG_FUNC("make_iter", (LangNativeFunc)NativeMakeIter, nullptr, 1, nullptr),
  LANG_FUNC("iter_created", (LangNativeFunc)NativeIterCreated, nullptr, 0, nullptr),
  LANG_FUNC("iter_destroyed", (LangNativeFunc)NativeIterDestroyed, nullptr, 0, nullptr),
  LANG_FUNC("make_big_list", (LangNativeFunc)NativeMakeBigList, nullptr, 1, nullptr),
  LANG_FUNC("make_big_string", (LangNativeFunc)NativeMakeBigString, nullptr, 1, nullptr),
  LANG_FUNC("make_dict", (LangNativeFunc)NativeMakeDict, nullptr, 1, nullptr),
  LANG_FUNC("make_set", (LangNativeFunc)NativeMakeSet, nullptr, 1, nullptr),
  LANG_FUNC("return_arg", (LangNativeFunc)NativeReturnArg, nullptr, -1, nullptr),
  LANG_FUNC("return_arg_as_object", (LangNativeFunc)NativeReturnArgAsObject, nullptr, 1, nullptr),
  LANG_FUNC("return_bytes", (LangNativeFunc)NativeReturnBytes, nullptr, 1, nullptr),
  LANG_FUNC("make_linked_obj", (LangNativeFunc)NativeMakeLinkedObject, nullptr, 1, nullptr),
  LANG_FUNC("make_temp_objs", (LangNativeFunc)NativeMakeTempObjects, nullptr, 1, nullptr),
  LANG_FUNC("yield_make_object", (LangNativeFunc)NativeYieldMakeObject, nullptr, 0, nullptr),
  LANG_FUNC("call_func", (LangNativeFunc)NativeCallFunc, nullptr, -1, nullptr),
  LANG_FUNC("save_func", (LangNativeFunc)NativeSaveFunc, nullptr, 1, nullptr),
  LANG_FUNC("call_saved", (LangNativeFunc)NativeCallSaved, nullptr, -1, nullptr),
  LANG_FUNC("make_obj_42", (LangNativeFunc)NativeMakeObj42, nullptr, 0, nullptr),
  LANG_FUNC("kw", (LangNativeFunc)NativeKw, nullptr, 3, kNativeKwArgNames),
  LANG_FUNC("kw_yield", (LangNativeFunc)NativeKwYield, nullptr, 1, kNativeKwYieldArgNames),
  // GC/RC ownership regression helpers
  LANG_FUNC("make_finalizing_pair", (LangNativeFunc)NativeMakeFinalizingPair, nullptr, 0, nullptr),
  LANG_FUNC("make_resurrect_obj", (LangNativeFunc)NativeMakeResurrectObj, nullptr, 0, nullptr),
  LANG_FUNC("release_resurrected", (LangNativeFunc)NativeReleaseResurrected, nullptr, 1, nullptr),
  LANG_FUNC("make_selfstore_obj", (LangNativeFunc)NativeMakeSelfStoreObj, nullptr, 0, nullptr),
  LANG_FUNC("make_throwing_finalizer_obj", (LangNativeFunc)NativeMakeThrowingFinalizerObj, nullptr, 0, nullptr),
  LANG_FUNC("make_peek_obj", (LangNativeFunc)NativeMakePeekObj, nullptr, 0, nullptr),
  LANG_FUNC("ns_peek_ok", (LangNativeFunc)NativeNsPeekOk, nullptr, 0, nullptr),
  LANG_FUNC("set_debug_cb", (LangNativeFunc)NativeSetDebugCb, nullptr, 1, nullptr),
  LANG_FUNC("get_debug_cb", (LangNativeFunc)NativeGetDebugCb, nullptr, 0, nullptr),
  // Call borrow-model regressions
  LANG_FUNC("call_and_churn", (LangNativeFunc)NativeCallAndChurn, nullptr, 1, nullptr),
  LANG_FUNC("call_retain_release", (LangNativeFunc)NativeCallRetainRelease, nullptr, 1, nullptr),
  LANG_FUNC("call_make_churn_release", (LangNativeFunc)NativeCallMakeChurnRelease, nullptr, -1, nullptr),
  LANG_FUNC_END,
};
static int ModuleInit(LangModuleApi *api) {
  if (LANG_REGISTER_FUNCTIONS(api, kTestNativeModFunctions)) {
    return 1;
  }
  LangSlot moduleNamespace = api->Module(api);
  g_moduleNamespace = LangSlotPtr(&moduleNamespace);
  return 0;
}
LANG_MODULE_ENTRY(ModuleInit);
