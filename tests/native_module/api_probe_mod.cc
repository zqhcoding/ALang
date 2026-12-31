// api_probe_mod -- probe fixture for the native-module API contract.
// Independent from test_native_mod.cc so established guards stay untouched.
//
// Registered functions (namespace apiProbe):
//   version          -> MakeInt(api->version)              (ABI handshake visibility)
//   ret_arg_string   -> returns args[0] directly (21.4 violation probe, STRING)
//   ret_arg_bytes    -> returns args[0] directly (21.4 violation probe, BYTES)
//   ret_arg_function -> returns args[0] directly (21.4 violation probe, FUNCTION)
//   make_unconsumed  -> Make* several values, returns void (call-end sweep probe)
//   obj_roundtrip    -> NewContainer + Set(name/age)       (object creation route)
//   list_consume     -> Set(args[0], value, append flag)   (container consumption route)
//   dict_put_into    -> Set(args[0], key, value)            (dict write event route)
//   set_add_into     -> Set(args[0], value)                 (set write event route)
//   raise_plain      -> RaiseError no typeName               (plain RuntimeError)
//   raise_typed      -> RaiseError "ProbeError"              (typed, MRO matching)
//   raise_ex         -> RaiseError with INT/FLOAT/STR extAttrs
//   call_cb          -> Retain + Call(x2) + Release (borrow model)
//   cb_into_gc_churn -> Call into an ALang callback that allocates heavily
//   hold_object      -> NewContainer + Retain, parked in a static (GC survival)
//   release_held     -> Release the parked object and return it
//   held_attr        -> read .tag of the parked object
//   yield_probe      -> CoroBlock + posted-callback resume, returns MakeInt(777)
//   call_yielder     -> Call(args[0]); the callback calls yield_probe
//                       nested inside a native call -> VM must reject (RuntimeError)
//   make_iter        -> NewIterator with a destroy-once counter
//   iter_destroyed   -> MakeInt(destroy count)
//   wrap*            -> Wrap/Unwrap/RemoveWrap contract probes (native data
//                       on objects: bind by (object, tag), peek/bump the
//                       payload, duplicate-tag and foreign-tag rejections,
//                       flags/structSize validation, explicit detach vs
//                       run-once finalize counting)
//   abiReady         -> LangModuleAbiReady on the live api and on damaged copies
//   import*          -> Import status, pending type, Import + Get, Import + Call
//   receiverTag, callWithReceiver, callWithoutReceiver, callKeyword,
//   callKeywordStatus -> Call and CallEx contract probes
//   onShutdown*      -> OnShutdown registration and cancellation
//   bindPoint*, point* -> native methods and constructor bound to an ALang class

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "lang_module.h"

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

static void RaiseErrEx(LangModuleApi *api, const char *typeName, const char *msg, const char *const *attrNames,
                       const LangSlot *attrValues, int attrCount) {
  LangErrorInfo info{};
  info.structSize = sizeof(LangErrorInfo);
  info.typeName = typeName;
  info.msg = msg;
  info.attrNames = attrNames;
  info.attrValues = attrValues;
  info.attrCount = attrCount;
  api->RaiseError(api, &info);
}

// NUL-terminated literal or buffer to a length-carried string slot.
static LangSlot MkStr(LangModuleApi *api, const char *s) { return api->MakeString(api, s, strlen(s)); }

static int g_iterDestroys = 0;

struct IterCtx {
  int next;
  int last;
};

static bool IterNext(LangModuleApi *api, void *ctx, LangSlot *out) {
  auto *it = static_cast<IterCtx *>(ctx);
  if (it->next > it->last) {
    return false;
  }
  *out = LangSlot{};
  out->type = LANG_SLOT_INT;
  out->value.intVal = it->next;
  it->next += 1;
  return true;
}

static void IterDestroy(LangModuleApi *, void *ctx) {
  delete static_cast<IterCtx *>(ctx);
  g_iterDestroys += 1;
}

// Object parked via Retain across GC churn.
static void *g_heldObject = nullptr;

struct YieldCtx {
  void *coro;
};

static void OnProbeYieldUnblock(LangModuleApi *api, void *ctx) {
  auto *data = static_cast<YieldCtx *>(ctx);
  LangWakeOpts wakeOpts{};
  wakeOpts.structSize = sizeof(LangWakeOpts);
  wakeOpts.frame = data->coro;
  wakeOpts.ioContext = data;
  int delivered = LANG_WAKE_REJECTED;
  api->coro->Wake(api, &wakeOpts, &delivered);
  api->loop->Stop(api);
}

static LangSlot ProbeVersion(LangModuleApi *api, void *, const LangSlot *, int) {
  return api->MakeInt(api, api->version);
}

// structSizesMatch() -- 1 when the structSize the VM reported for the core
// table and for every domain table equals the size of the same type in this
// module's copy of the header (the module and the VM come from one checkout).
static LangSlot ProbeStructSizesMatch(LangModuleApi *api, void *, const LangSlot *, int) {
  const bool coreOk = api->structSize == sizeof(LangModuleApi);
  const bool coroOk = api->coro->structSize == sizeof(LangCoroApi);
  const bool debugOk = api->debug->structSize == sizeof(LangDebugApi);
  const bool vmOk = api->vm->structSize == sizeof(LangVmApi);
  const bool loopOk = api->loop->structSize == sizeof(LangLoopApi);
  const bool objectOk = api->object->structSize == sizeof(LangObjectApi);
  const bool policyOk = api->policy->structSize == sizeof(LangPolicyApi);
  return api->MakeBool(api, coreOk && coroOk && debugOk && vmOk && loopOk && objectOk && policyOk ? 1 : 0);
}

// Returning args[i] directly is legal under the borrow model: object/iterator/
// function slots are call-scope borrows the VM self-references in the return
// conversion, and string/bytes staging is consumed exactly once behind a
// by-pointer release guard. These probes pin the round trip for string/bytes/
// function arg slots.
static LangSlot ProbeRetArgString(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)api;
  if (argc < 1) {
    return api->MakeVoid(api);
  }
  return args[0];
}

static LangSlot ProbeRetArgBytes(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)api;
  if (argc < 1) {
    return api->MakeVoid(api);
  }
  return args[0];
}

static LangSlot ProbeRetArgFunction(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)api;
  if (argc < 1) {
    return api->MakeVoid(api);
  }
  return args[0];
}

// Several Make* values are created and deliberately NOT handed to the VM.
// The call-end sweep must reclaim every one of them (leak gate).
static LangSlot ProbeMakeUnconsumed(LangModuleApi *api, void *, const LangSlot *, int) {
  for (int i = 0; i < 8; ++i) {
    std::string label = "unconsumed-string-" + std::to_string(i);
    api->MakeString(api, label.data(), label.size());
  }
  api->MakeBytes(api, "unconsumed-bytes-payload", 23);
  api->NewContainer(api, LANG_CONTAINER_NONE);
  return api->MakeVoid(api);
}

static LangSlot ProbeObjRoundtrip(LangModuleApi *api, void *, const LangSlot *, int) {
  LangSlot obj = api->NewContainer(api, LANG_CONTAINER_NONE);
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "name", strlen("name")), MkStr(api, "probe"),
           LANG_SET_PUT);
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "age", strlen("age")), api->MakeInt(api, 33),
           LANG_SET_PUT);
  return obj;
}

// Container consumption route (documented exception): the element
// is consumed by the append-flag Set, the list itself was created by the caller.
static LangSlot ProbeListConsume(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_OBJECT) {
    return api->MakeVoid(api);
  }
  api->Set(api, args[0], api->MakeVoid(api), MkStr(api, "pushed-by-native"), LANG_SET_APPEND);
  return api->MakeVoid(api);
}

// Dict write-event route: the dict is created by the caller, the key and
// the value are fresh Make* handouts (the dict Set consumes the value's pin).
static LangSlot ProbeDictPutInto(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_OBJECT) {
    return api->MakeVoid(api);
  }
  api->Set(api, args[0], MkStr(api, "put-by-native"), api->MakeInt(api, 77), LANG_SET_PUT);
  return api->MakeVoid(api);
}

// Set write-event route: the set is created by the caller, the element is a
// fresh Make* handout (the set write consumes its pin).
static LangSlot ProbeSetAddInto(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_OBJECT) {
    return api->MakeVoid(api);
  }
  api->Set(api, args[0], api->MakeInt(api, 78), api->MakeInt(api, 78), LANG_SET_PUT);
  return api->MakeVoid(api);
}

// Variadic int probe: reports the delivered arg count and the sum of the
// int args. The method-frame arg-delivery repro (test_native_method_
// frame_args.al) drives it with 15 positional ints from a class method.
static LangSlot ProbeSumArgs(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  int64_t sum = 0;
  for (int i = 0; i < argc; ++i) {
    if (args[i].type == LANG_SLOT_INT) {
      sum += args[i].value.intVal;
    }
  }
  LangSlot out = api->NewContainer(api, LANG_CONTAINER_DICT);
  api->Set(api, out, MkStr(api, "argc"), api->MakeInt(api, argc), LANG_SET_PUT);
  api->Set(api, out, MkStr(api, "sum"), api->MakeInt(api, sum), LANG_SET_PUT);
  return out;
}

// Position-weighted variadic int probe: reports the delivered arg count and
// the sum of (position * int value) with 1-based positions. A plain sum only
// pins the delivered multiset of values; the position weighting pins the 1:1
// positional mapping itself -- any swap, shift, or overwrite of the delivered
// order changes the weighted sum while leaving the plain sum untouched. Bool
// and non-int args contribute 0, so a trailing false attribute arg shifts the
// weighting of nothing and is reported only through argc.
static LangSlot ProbeWeightedSumArgs(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  int64_t wsum = 0;
  for (int i = 0; i < argc; ++i) {
    if (args[i].type == LANG_SLOT_INT) {
      wsum += static_cast<int64_t>(i + 1) * args[i].value.intVal;
    }
  }
  LangSlot out = api->NewContainer(api, LANG_CONTAINER_DICT);
  api->Set(api, out, MkStr(api, "argc"), api->MakeInt(api, argc), LANG_SET_PUT);
  api->Set(api, out, MkStr(api, "wsum"), api->MakeInt(api, wsum), LANG_SET_PUT);
  return out;
}

static LangSlot ProbeRaisePlain(LangModuleApi *api, void *, const LangSlot *, int) {
  RaiseErr(api, "RuntimeError", "probe-plain-error");
  return api->MakeVoid(api);
}

static LangSlot ProbeRaiseTyped(LangModuleApi *api, void *, const LangSlot *, int) {
  RaiseErr(api, "ProbeError", "probe-typed-msg");
  return api->MakeVoid(api);
}

static LangSlot ProbeRaiseEx(LangModuleApi *api, void *, const LangSlot *, int) {
  static const char *kNames[] = {"code", "ratio", "tag"};
  LangSlot vals[3];
  vals[0].type = LANG_SLOT_INT;
  vals[0].value.intVal = 42;
  vals[1].type = LANG_SLOT_FLOAT;
  vals[1].value.floatVal = 1.5;
  vals[2].type = LANG_SLOT_STRING;
  vals[2].value.strVal = "tagval";
  RaiseErrEx(api, "ProbeEx", "probe-ex-msg", kNames, vals, 3);
  return api->MakeVoid(api);
}

// raiseLongAttr() -- raises with one extension attribute whose name is
// longer than a small-string buffer, so its storage is a heap allocation.
static LangSlot ProbeRaiseLongAttr(LangModuleApi *api, void *, const LangSlot *, int) {
  static const char *kNames[] = {"aVeryLongExtensionAttributeName"};
  LangSlot vals[1];
  vals[0].type = LANG_SLOT_STRING;
  vals[0].value.strVal = "long-attr-value";
  RaiseErrEx(api, "ProbeError", "probe-long-attr", kNames, vals, 1);
  return api->MakeVoid(api);
}

// pendingAttrName(fn) -- calls fn through Call (fn raises with an extension
// attribute), consumes the pending report and returns the attribute name as
// the report presents it. Small allocations churn the heap between the
// report's consumption and the read, so a name handed out as a pointer into
// the consumed report's storage comes back corrupted.
static LangSlot ProbePendingAttrName(LangModuleApi *api, void *, const LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_FUNCTION) {
    return api->MakeString(api, "", 0);
  }
  LangSlot r = api->MakeVoid(api);
  api->Call(api, args[0], nullptr, 0, &r);
  LangErrorInfo info;
  LANG_STRUCT_INIT(info);
  if (!api->PendingError(api, &info) || info.attrCount < 1 || info.attrNames == nullptr ||
      info.attrNames[0] == nullptr) {
    return api->MakeString(api, "", 0);
  }
  void *junk[64];
  int churned = 0;
  for (int i = 0; i < 64; ++i) {
    junk[i] = malloc(40);
    if (junk[i] != nullptr) {
      memset(junk[i], 'X', 40);
      ++churned;
    }
  }
  const char *name = info.attrNames[0];
  LangSlot out = api->MakeString(api, name, strlen(name));
  for (int i = 0; i < churned; ++i) {
    free(junk[i]);
  }
  return out;
}

// callThrowing(cb, obj) -- calls cb with obj through Call; cb throws. Returns
// the call status when the pending report was consumed, or -1 when it was not.
static LangSlot ProbeCallThrowing(LangModuleApi *api, void *, const LangSlot *args, int argc) {
  if (argc < 2 || args[0].type != LANG_SLOT_FUNCTION) {
    return api->MakeInt(api, -2);
  }
  LangSlot fn{};
  if (api->Retain(api, args[0], &fn) != LANG_OK) {
    return api->MakeInt(api, -3);
  }
  LangSlot r = api->MakeVoid(api);
  LangStatus st = api->Call(api, fn, &args[1], 1, &r);
  api->Release(api, fn);
  LangErrorInfo info;
  LANG_STRUCT_INIT(info);
  if (!api->PendingError(api, &info)) {
    return api->MakeInt(api, -1);
  }
  return api->MakeInt(api, static_cast<int64_t>(st));
}

// retainRelease(slot) -- Retain followed by Release; returns the Release status.
static LangSlot ProbeRetainRelease(LangModuleApi *api, void *, const LangSlot *args, int argc) {
  if (argc < 1) {
    return api->MakeInt(api, -1);
  }
  LangSlot handle{};
  LangStatus st = api->Retain(api, args[0], &handle);
  if (st != LANG_OK) {
    return api->MakeInt(api, 100 + static_cast<int64_t>(st));
  }
  st = api->Release(api, handle);
  return api->MakeInt(api, static_cast<int64_t>(st));
}

// retainNullOut(fn) -- Retain a function value with no out slot; the status
// must report the misuse instead of dereferencing the missing slot.
static LangSlot ProbeRetainNullOut(LangModuleApi *api, void *, const LangSlot *args, int argc) {
  if (argc < 1) {
    return api->MakeInt(api, -1);
  }
  return api->MakeInt(api, static_cast<int64_t>(api->Retain(api, args[0], nullptr)));
}

static LangSlot ProbeCallCb(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_FUNCTION) {
    return api->MakeVoid(api);
  }
  LangSlot fn{};
  api->Retain(api, args[0], &fn);
  int64_t sum = 0;
  for (int i = 1; i <= 2; ++i) {
    LangSlot arg;
    arg.type = LANG_SLOT_INT;
    arg.value.intVal = i;
    LangSlot r = api->MakeVoid(api);
    api->Call(api, fn, &arg, 1, &r);
    if (r.type == LANG_SLOT_INT) {
      sum += r.value.intVal;
    }
  }
  api->Release(api, fn);
  return api->MakeInt(api, sum);
}

// Calls the ALang callback; the callback allocates a large string so the
// Call result (scope borrow) crosses GC churn before transfer.
static LangSlot ProbeCbIntoGcChurn(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_FUNCTION) {
    return api->MakeVoid(api);
  }
  LangSlot fn{};
  api->Retain(api, args[0], &fn);
  LangSlot arg;
  arg.type = LANG_SLOT_INT;
  arg.value.intVal = 5000;
  LangSlot r = api->MakeVoid(api);
  api->Call(api, fn, &arg, 1, &r);
  api->Release(api, fn);
  return r;
}

// ensureModule(name) -- triggers the VM's on-demand native-module load via
// the module-api wrapper, once per call. Calling it twice for the same name
// exercises the cache-hit path: the wrapper balances the returned reference
// with an unref, so a borrow-returning hit path would consume the cache's
// own unit and free the cached namespace (the second on-demand load crash).
// callModuleSameArray(cb) -- calls another module's function through
// Call passing THE SAME argument array twice. Under the borrow model the
// call takes its own references and the caller's array (built from a raw
// literal slot) stays intact and reusable. Returns 1 when both calls
// produced the expected result.
static LangSlot ProbeCallModuleSameArray(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)args;
  (void)argc;
  LangSlot strArg;
  strArg.type = LANG_SLOT_STRING;
  strArg.value.strVal = "41";
  strArg.strLen = 2;
  LangSlot callArgs[1] = {strArg};
  LangSlot jsonNs = api->MakeVoid(api);
  LangSlot parseFn = api->MakeVoid(api);
  if (api->vm->Import(api, "json", &jsonNs) == LANG_OK) {
    parseFn = api->Get(api, jsonNs, api->MakeString(api, "parse", 5), LANG_READ_HAND_OUT);
  }
  LangSlot r1 = api->MakeVoid(api);
  api->Call(api, parseFn, callArgs, 1, &r1);
  LangSlot r2 = api->MakeVoid(api);
  api->Call(api, parseFn, callArgs, 1, &r2);
  int ok = r1.type == LANG_SLOT_INT && r2.type == LANG_SLOT_INT && r1.value.intVal == 41 && r2.value.intVal == 41;
  return api->MakeInt(api, ok ? 1 : 0);
}

// freeFunctionAfterSetAttr(cb) -- stores a function slot onto an object
// (the store takes its own reference; the caller's slot is a borrow), then
// Releases the borrow twice. The slot carries no module reference, so both
// releases are safe no-ops - never a double delete.
static LangSlot ProbeFreeFunctionAfterSetAttr(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)args;
  (void)argc;
  if (argc < 1 || args[0].type != LANG_SLOT_FUNCTION) {
    RaiseErr(api, "TypeError", "freeFunctionAfterSetAttr requires a function");
    return api->MakeVoid(api);
  }
  LangSlot obj = api->NewContainer(api, LANG_CONTAINER_NONE);
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "cb", strlen("cb")), args[0], LANG_SET_PUT);
  api->Release(api, args[0]);
  api->Release(api, args[0]);
  return api->MakeVoid(api);
}

static LangSlot ProbeEnsureModule(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    RaiseErr(api, "TypeError", "ensureModule requires a module name string");
    return api->MakeVoid(api);
  }
  // Import loads a native module on demand and hands out its namespace.
  LangSlot ns = api->MakeVoid(api);
  LangStatus st = api->vm->Import(api, args[0].value.strVal, &ns);
  return api->MakeInt(api, st == LANG_OK ? 1 : 0);
}

// listReadSum(l) -- walks the caller's list the way a native module does,
// with the module API's Len and Get, and returns the sum of the
// integer elements. listGetAt(l, i) -- returns one element of the caller's
// list through Get.
static LangSlot ProbeListReadSum(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_OBJECT) {
    RaiseErr(api, "TypeError", "listReadSum requires a list");
    return api->MakeVoid(api);
  }
  const int count = api->Len(api, args[0]);
  int64_t sum = 0;
  for (int i = 0; i < count; ++i) {
    LangSlot elem = api->Get(api, args[0], api->MakeInt(api, i), LANG_READ_HAND_OUT);
    if (elem.type == LANG_SLOT_INT) {
      sum += elem.value.intVal;
    }
  }
  return api->MakeInt(api, sum);
}

static LangSlot ProbeListGetAt(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc < 2 || args[1].type != LANG_SLOT_INT) {
    RaiseErr(api, "TypeError", "listGetAt requires a list and an index");
    return api->MakeVoid(api);
  }
  return api->Get(api, args[0], api->MakeInt(api, static_cast<int>(args[1].value.intVal)), LANG_READ_HAND_OUT);
}

// listIterChild(l) -- walks the caller's list with Iter/Next and returns the
// first element that is a container. The element leaves through the native
// function's result, the way a module hands a stored value back to ALang.
static LangSlot ProbeListIterChild(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_OBJECT) {
    RaiseErr(api, "TypeError", "listIterChild requires a list");
    return api->MakeVoid(api);
  }
  LangSlot found = api->MakeVoid(api);
  LangSlot retained{};
  LangSlot iterSlot9 = api->Iter(api, args[0], LANG_READ_HAND_OUT);
  LangSlot iterKey9{};
  iterKey9.type = LANG_SLOT_VOID;
  LangSlot iterVal9{};
  iterVal9.type = LANG_SLOT_VOID;
  while (api->Next(api, iterSlot9, &iterKey9, &iterVal9)) {
    if ([&](LangModuleApi *cbApi, LangSlot *elem, void *ctx) {
          if (elem->type != LANG_SLOT_OBJECT) {
            return 0;
          }
          // A real module-owned reference keeps the object alive through the
          // rest of the walk; released below before the hand-back (the
          // returned slot's conversion takes its own reference).
          cbApi->Retain(cbApi, *elem, &retained);
          *static_cast<LangSlot *>(ctx) = *elem;
          return 1;
        }(api, &iterVal9, &found) != 0) {
      break;
    }
  };
  if (retained.type == LANG_SLOT_OBJECT) {
    api->Release(api, retained);
  }
  return found;
}

// dictIterChild(d, key) -- walks the caller's dict with Iter/Next and returns
// the value stored under key when that value is a container.
struct DictChildSearch {
  const char *wanted;
  LangSlot found;
};

static LangSlot ProbeDictIterChild(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc < 2 || args[0].type != LANG_SLOT_OBJECT || args[1].type != LANG_SLOT_STRING) {
    RaiseErr(api, "TypeError", "dictIterChild requires a dict and a key");
    return api->MakeVoid(api);
  }
  DictChildSearch search;
  search.wanted = args[1].value.strVal;
  search.found = api->MakeVoid(api);
  LangSlot retained{};
  LangSlot iterSlot10 = api->Iter(api, args[0], LANG_READ_HAND_OUT);
  LangSlot iterKey10{};
  iterKey10.type = LANG_SLOT_VOID;
  LangSlot iterVal10{};
  iterVal10.type = LANG_SLOT_VOID;
  while (api->Next(api, iterSlot10, &iterKey10, &iterVal10)) {
    if ([&](LangModuleApi *cbApi, LangSlot *key, LangSlot *val, void *ctx) {
          auto *search = static_cast<DictChildSearch *>(ctx);
          if (search->found.type != LANG_SLOT_VOID || val->type != LANG_SLOT_OBJECT || key->type != LANG_SLOT_STRING ||
              strcmp(key->value.strVal, search->wanted) != 0) {
            return 0;
          }
          cbApi->Retain(cbApi, *val, &retained);
          search->found = *val;
          return 1;
        }(api, &iterKey10, &iterVal10, &search) != 0) {
      break;
    }
  };
  if (retained.type == LANG_SLOT_OBJECT) {
    api->Release(api, retained);
  }
  return search.found;
}

// dictGetAttr(d, name) -- reads one entry of the caller's dict through
// the attribute read entry (Get on a plain object).
static LangSlot ProbeDictGetAttr(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc < 2 || args[0].type != LANG_SLOT_OBJECT || args[1].type != LANG_SLOT_STRING) {
    RaiseErr(api, "TypeError", "dictGetAttr requires a dict and a key");
    return api->MakeVoid(api);
  }
  return api->Get(api, LangSlotObject(args[0].value.ptrVal),
                  api->MakeString(api, args[1].value.strVal, strlen(args[1].value.strVal)), LANG_READ_HAND_OUT);
}

// dictIterStop: fills a dict, walks it with Iter/Next and stops after the
// first callback hit. Returns the number of visited entries - the walk must
// terminate at 1, not run through every bucket (the ForEach lambda's
// nonzero return only exited the lambda, not the traversal).
static LangSlot ProbeDictIterStop(LangModuleApi *api, void *, const LangSlot *, int) {
  LangSlot dict = api->NewContainer(api, LANG_CONTAINER_DICT);
  for (int i = 0; i < 8; ++i) {
    api->Set(api, dict, api->MakeInt(api, i), api->MakeInt(api, i * 10), LANG_SET_PUT);
  }
  int visited = 0;
  LangSlot iterSlot11 = api->Iter(api, dict, LANG_READ_HAND_OUT);
  LangSlot iterKey11{};
  iterKey11.type = LANG_SLOT_VOID;
  LangSlot iterVal11{};
  iterVal11.type = LANG_SLOT_VOID;
  while (api->Next(api, iterSlot11, &iterKey11, &iterVal11)) {
    if ([](LangModuleApi *, LangSlot *key, LangSlot *, void *ctx) {
          int *count = static_cast<int *>(ctx);
          ++*count;
          (void)key;
          return 1;  // stop after the first entry
        }(api, &iterKey11, &iterVal11, &visited) != 0) {
      break;
    }
  };
  return api->MakeInt(api, visited);
}

// listIterStop: same stop contract for the List arm (already correct, kept
// as the comparison leg of the guard).
static LangSlot ProbeListIterStop(LangModuleApi *api, void *, const LangSlot *, int) {
  LangSlot list = api->NewContainer(api, LANG_CONTAINER_LIST);
  for (int i = 0; i < 8; ++i) {
    api->Set(api, list, api->MakeVoid(api), api->MakeInt(api, i), LANG_SET_APPEND);
  }
  int visited = 0;
  LangSlot iterSlot12 = api->Iter(api, list, LANG_READ_HAND_OUT);
  LangSlot iterKey12{};
  iterKey12.type = LANG_SLOT_VOID;
  LangSlot iterVal12{};
  iterVal12.type = LANG_SLOT_VOID;
  while (api->Next(api, iterSlot12, &iterKey12, &iterVal12)) {
    if ([](LangModuleApi *, LangSlot *, void *ctx) {
          int *count = static_cast<int *>(ctx);
          ++*count;
          return 1;
        }(api, &iterVal12, &visited) != 0) {
      break;
    }
  };
  return api->MakeInt(api, visited);
}

// setIterStop: same stop contract for the Set arm.
static LangSlot ProbeSetIterStop(LangModuleApi *api, void *, const LangSlot *, int) {
  LangSlot set = api->NewContainer(api, LANG_CONTAINER_SET);
  for (int i = 0; i < 8; ++i) {
    api->Set(api, set, api->MakeInt(api, i), api->MakeInt(api, i), LANG_SET_PUT);
  }
  int visited = 0;
  LangSlot iterSlot13 = api->Iter(api, set, LANG_READ_HAND_OUT);
  LangSlot iterKey13{};
  iterKey13.type = LANG_SLOT_VOID;
  LangSlot iterVal13{};
  iterVal13.type = LANG_SLOT_VOID;
  while (api->Next(api, iterSlot13, &iterKey13, &iterVal13)) {
    if ([](LangModuleApi *, LangSlot *, void *ctx) {
          int *count = static_cast<int *>(ctx);
          ++*count;
          return 1;
        }(api, &iterVal13, &visited) != 0) {
      break;
    }
  };
  return api->MakeInt(api, visited);
}

// iterVisitsAll: the zero-return callback must still visit every entry
// (stop-contract plumbing must not invert the walk).
static LangSlot ProbeIterVisitsAll(LangModuleApi *api, void *, const LangSlot *, int) {
  LangSlot dict = api->NewContainer(api, LANG_CONTAINER_DICT);
  for (int i = 0; i < 8; ++i) {
    api->Set(api, dict, api->MakeInt(api, i), api->MakeInt(api, i * 10), LANG_SET_PUT);
  }
  int visited = 0;
  LangSlot iterSlot14 = api->Iter(api, dict, LANG_READ_HAND_OUT);
  LangSlot iterKey14{};
  iterKey14.type = LANG_SLOT_VOID;
  LangSlot iterVal14{};
  iterVal14.type = LANG_SLOT_VOID;
  while (api->Next(api, iterSlot14, &iterKey14, &iterVal14)) {
    if ([](LangModuleApi *, LangSlot *, LangSlot *, void *ctx) {
          ++*static_cast<int *>(ctx);
          return 0;
        }(api, &iterKey14, &iterVal14, &visited) != 0) {
      break;
    }
  };
  LangSlot list = api->NewContainer(api, LANG_CONTAINER_LIST);
  for (int i = 0; i < 8; ++i) {
    api->Set(api, list, api->MakeVoid(api), api->MakeInt(api, i), LANG_SET_APPEND);
  }
  int listVisited = 0;
  LangSlot iterSlot15 = api->Iter(api, list, LANG_READ_HAND_OUT);
  LangSlot iterKey15{};
  iterKey15.type = LANG_SLOT_VOID;
  LangSlot iterVal15{};
  iterVal15.type = LANG_SLOT_VOID;
  while (api->Next(api, iterSlot15, &iterKey15, &iterVal15)) {
    if ([](LangModuleApi *, LangSlot *, void *ctx) {
          ++*static_cast<int *>(ctx);
          return 0;
        }(api, &iterVal15, &listVisited) != 0) {
      break;
    }
  };
  return api->MakeInt(api, visited == 8 && listVisited == 8 ? 1 : 0);
}

// callFnNegativeArgc: Call with a negative argc must raise a
// script-catchable TypeError, not a huge allocation (std::length_error
// escaped as a crash-shaped failure before the guard).
static LangSlot ProbeCallFnNegativeArgc(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)argc;
  if (argc < 1 || args[0].type != LANG_SLOT_FUNCTION) {
    RaiseErr(api, "TypeError", "callFnNegativeArgc requires a function");
    return api->MakeVoid(api);
  }
  LangSlot fn{};
  api->Retain(api, args[0], &fn);
  LangSlot r = api->MakeVoid(api);
  LangStatus st = api->Call(api, fn, nullptr, -1, &r);
  api->Release(api, fn);
  return api->MakeInt(api, st);
}

static LangSlot ProbeStatusPlain(LangModuleApi *api, void *, const LangSlot *, int);

static LangSlot ProbeAtomicProbeRegistered(LangModuleApi *api, void *data, const LangSlot *args, int argc);

// The first row is valid and the second carries an empty name: the whole
// table is rejected and the first row must not stay registered.
static const LangFunctionReg kProbeAtomicTable[] = {
  LANG_FUNC("atomicProbeA", ProbeStatusPlain, nullptr, 0, nullptr),
  LANG_FUNC("", ProbeStatusPlain, nullptr, 0, nullptr),
  LANG_FUNC_END,
};

static LangSlot ProbeRegisterAtomicTable(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)data;
  (void)args;
  (void)argc;
  int failedIndex = -1;
  LangStatus st = api->RegisterFunctions(api, kProbeAtomicTable, &failedIndex);
  // 0 = accepted; otherwise 100 + the failed row index.
  return api->MakeInt(api, st == LANG_OK ? 0 : 100 + failedIndex);
}

static LangSlot ProbeAtomicProbeRegistered(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)data;
  (void)args;
  (void)argc;
  LangSlot module = api->Module(api);
  LangSlot name = api->MakeString(api, "atomicProbeA", 12);
  return api->MakeInt(api, api->Has(api, module, name) ? 1 : 0);
}

// callFnBadName: registering an empty function name must raise, and a
// duplicate registration of an existing name must raise too (no silent
// overwrite). The duplicate leg targets the probe module's own namespace
// (registerProbeName is registered above), driven from the script.
static const LangFunctionReg kProbeEmptyNameReg[] = {
  LANG_FUNC("", ProbeStatusPlain, nullptr, 0, nullptr),
  LANG_FUNC_END,
};

static const LangFunctionReg kProbeDupNameReg[] = {
  LANG_FUNC("registerProbeName", ProbeStatusPlain, nullptr, 0, nullptr),
  LANG_FUNC_END,
};

static LangSlot ProbeRegisterEmptyName(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)args;
  (void)argc;
  int failedIndex = -1;
  LangStatus st = api->RegisterFunctions(api, kProbeEmptyNameReg, &failedIndex);
  // 0 = accepted; 1 = rejected; the failed row index follows.
  return api->MakeInt(api, st == LANG_OK ? 0 : 100 + failedIndex);
}

static LangSlot ProbeRegisterDupName(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)args;
  (void)argc;
  int failedIndex = -1;
  LangStatus st = api->RegisterFunctions(api, kProbeDupNameReg, &failedIndex);
  // 0 = accepted; otherwise 100 + the failed row index.
  return api->MakeInt(api, st == LANG_OK ? 0 : 100 + failedIndex);
}

static LangSlot ProbeRegisterProbeName(LangModuleApi *api, void *, const LangSlot *, int) {
  return api->MakeInt(api, 7);
}

static LangSlot ProbeHoldObject(LangModuleApi *api, void *, const LangSlot *, int) {
  LangSlot obj = api->NewContainer(api, LANG_CONTAINER_NONE);
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "tag", strlen("tag")), MkStr(api, "held"),
           LANG_SET_PUT);
  g_heldObject = obj.value.ptrVal;
  api->Retain(api, obj, nullptr);
  return api->MakeVoid(api);
}

// Get against an ALang-created class instance: declared fields (flat
// storage), dynamic attrs (attrs hash) and dict keys must all resolve.
// Returns a dict of the reads; void fields stay void in the dict.
static LangSlot ProbeReadFields(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_OBJECT) {
    RaiseErr(api, "TypeError", "readFields requires an object");
    return api->MakeVoid(api);
  }
  void *obj = args[0].value.ptrVal;
  const char *names[] = {"r", "g", "b", "kind", "label", "missing", "dyn"};
  LangSlot d = api->NewContainer(api, LANG_CONTAINER_DICT);
  for (const char *name : names) {
    LangSlot v = api->Get(api, LangSlotObject(obj), api->MakeString(api, name, strlen(name)), LANG_READ_HAND_OUT);
    LangSlot k = MkStr(api, name);
    api->Set(api, d, k, v, LANG_SET_PUT);
  }
  return d;
}

static LangSlot ProbeHeldAttr(LangModuleApi *api, void *, const LangSlot *, int) {
  if (g_heldObject == nullptr) {
    return api->MakeVoid(api);
  }
  return api->Get(api, LangSlotObject(g_heldObject), api->MakeString(api, "tag", strlen("tag")), LANG_READ_HAND_OUT);
}

static LangSlot ProbeReleaseHeld(LangModuleApi *api, void *, const LangSlot *, int) {
  if (g_heldObject == nullptr) {
    return api->MakeVoid(api);
  }
  LangSlot obj;
  obj.type = LANG_SLOT_OBJECT;
  obj.value.ptrVal = g_heldObject;
  g_heldObject = nullptr;
  // ReleaseToBorrow gives up the module-owned pin and hands back a call-scope borrow:
  // the returned slot's conversion takes the VM's own reference.
  LangSlot borrow{};
  api->ReleaseToBorrow(api, obj, &borrow);
  return borrow;
}

static LangSlot ProbeYieldProbe(LangModuleApi *api, void *, const LangSlot *, int) {
  if (api->coro->ResumeContext(api) != nullptr) {
    auto *ctx = static_cast<YieldCtx *>(api->coro->ResumeContext(api));
    delete ctx;
    return api->MakeInt(api, 777);
  }
  auto *ctx = new YieldCtx{api->coro->Frame(api)};
  api->loop->Post(api, OnProbeYieldUnblock, ctx);
  // A nested-block refusal reports through the status channel before the
  // resume ever delivered ctx back (the posted callback's Wake is then
  // rejected), so the ctx would leak without the release here.
  {
    LangParkOpts parkOpts{};
    parkOpts.structSize = sizeof(LangParkOpts);
    parkOpts.ioContext = ctx;
    int resumed = LANG_RESUMED;
    if (api->coro->Park(api, &parkOpts, &resumed) != LANG_OK) {
      delete ctx;
      return api->MakeVoid(api);
    }
  }
  return api->MakeVoid(api);
}

// Calls an ALang callback that itself calls yield_probe(): a nested CoroBlock
// inside a native call must be rejected by the VM with a RuntimeError.
static LangSlot ProbeCallYielder(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_FUNCTION) {
    return api->MakeVoid(api);
  }
  LangSlot fn{};
  api->Retain(api, args[0], &fn);
  // The callback fails inside a nested park: Call reports it through the
  // pending-error slot, so the retained function releases on every path.
  LangSlot r = api->MakeVoid(api);
  api->Call(api, fn, nullptr, 0, &r);
  api->Release(api, fn);
  return r;
}

static LangSlot ProbeMakeIter(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  int last = 2;
  if (argc >= 1 && args[0].type == LANG_SLOT_INT) {
    last = static_cast<int>(args[0].value.intVal);
  }
  auto *ctx = new IterCtx{0, last};
  return api->NewIterator(api, ctx, IterNext, IterDestroy);
}

static LangSlot ProbeIterDestroyed(LangModuleApi *api, void *, const LangSlot *, int) {
  return api->MakeInt(api, g_iterDestroys);
}

// Status-form error reporting: report via RaiseError and
// return normally - the VM raises the equivalent typed exception at the call
// boundary. No C++ exception leaves this translation unit.
static LangSlot ProbeStatusPlain(LangModuleApi *api, void *, const LangSlot *, int) {
  RaiseErr(api, nullptr, "status plain failure");
  return api->MakeVoid(api);
}

static LangSlot ProbeStatusTyped(LangModuleApi *api, void *, const LangSlot *, int) {
  RaiseErr(api, "ProbeStatusError", "status typed failure");
  return api->MakeInt(api, -1);  // return value is discarded by the boundary
}

// The pending slot is per invocation: a function that reports nothing after
// an earlier invocation reported must run cleanly (no stale pending error
// leaking across calls on the same thread's api struct).
static LangSlot ProbeStatusClean(LangModuleApi *api, void *, const LangSlot *, int) { return api->MakeInt(api, 7); }

// scopeBatch(n) -- OpenScope, hand out n strings into a list, read two
// back inside the scope, CloseScope (batch release), then create one more
// string after the close. Returns 1 when the in-scope reads and the
// post-close creation both work, 0 otherwise.
static LangSlot ProbeScopeBatch(LangModuleApi *api, void *, const LangSlot *args, int argc) {
  int64_t n = argc > 0 && args[0].type == LANG_SLOT_INT ? args[0].value.intVal : 8;
  if (api->OpenScope(api) != LANG_OK) {
    return api->MakeInt(api, 0);
  }
  LangSlot list = api->NewContainer(api, LANG_CONTAINER_LIST);
  for (int64_t i = 0; i < n; ++i) {
    std::string text = "scope-item-" + std::to_string(i);
    api->Set(api, list, api->MakeVoid(api), api->MakeString(api, text.data(), text.size()), LANG_SET_APPEND);
  }
  LangSlot first = api->Get(api, list, api->MakeInt(api, 0), LANG_READ_HAND_OUT);
  LangSlot last = api->Get(api, list, api->MakeInt(api, n - 1), LANG_READ_HAND_OUT);
  bool ok = first.type == LANG_SLOT_STRING && last.type == LANG_SLOT_STRING;
  api->CloseScope(api);
  // The batch is released here; the module keeps working afterwards.
  LangSlot after = api->MakeString(api, "after-scope", strlen("after-scope"));
  if (ok && after.type == LANG_SLOT_STRING) {
    return api->MakeInt(api, 1);
  }
  return api->MakeInt(api, 0);
}

// scopeNested() -- open two nested scopes, churn handouts inside the inner
// one, close the inner scope, verify an outer-scope string's payload stays
// readable, then close the outer scope. Returns 1/0.
static LangSlot ProbeScopeNested(LangModuleApi *api, void *, const LangSlot *, int) {
  if (api->OpenScope(api) != LANG_OK) {
    return api->MakeInt(api, 0);
  }
  LangSlot outerItem = api->MakeString(api, "outer", 5);
  if (api->OpenScope(api) != LANG_OK) {
    api->CloseScope(api);
    return api->MakeInt(api, 0);
  }
  LangSlot churn = api->MakeVoid(api);
  for (int i = 0; i < 100; ++i) {
    churn = api->MakeInt(api, i);
  }
  api->CloseScope(api);
  // Only the inner scope released; the outer handout must still be live.
  bool payloadOk = outerItem.type == LANG_SLOT_STRING && outerItem.value.strVal != nullptr &&
                   strncmp(outerItem.value.strVal, "outer", 5) == 0;
  api->CloseScope(api);
  return api->MakeInt(api, payloadOk && churn.type == LANG_SLOT_INT ? 1 : 0);
}

// Cross-call retained string: the handle parks in a static; a second native
// call reads the payload, proving the handing call's sweep did not free it.
static LangSlot g_retainedString{};

static LangSlot ProbeRetainStringCrossCall(LangModuleApi *api, void *, const LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    return api->MakeInt(api, 0);
  }
  LangSlot handle{};
  if (api->Retain(api, args[0], &handle) != LANG_OK) {
    return api->MakeInt(api, 0);
  }
  g_retainedString = handle;
  return api->MakeInt(api, 1);
}

static LangSlot ProbeReadRetainedString(LangModuleApi *api, void *, const LangSlot *, int) {
  if (g_retainedString.type != LANG_SLOT_STRING || g_retainedString.value.strVal == nullptr) {
    return api->MakeString(api, "", 0);
  }
  return api->MakeString(api, g_retainedString.value.strVal, LangSlotStrLen(&g_retainedString));
}

static LangSlot ProbeReleaseRetainedString(LangModuleApi *api, void *, const LangSlot *, int) {
  if (g_retainedString.type == LANG_SLOT_STRING) {
    api->Release(api, g_retainedString);
    g_retainedString = LangSlot{};
  }
  return api->MakeInt(api, 1);
}

// callSameStringTwice(cb, s) -- Call the callback twice with THE SAME
// string slot; Call deep-copies arguments, so both calls must see the full
// payload. The callback returns the byte length it saw; the probe returns
// 1 when the sum equals twice the slot's length, 0 otherwise.
static LangSlot ProbeCallSameStringTwice(LangModuleApi *api, void *, const LangSlot *args, int argc) {
  if (argc < 2 || args[0].type != LANG_SLOT_FUNCTION || args[1].type != LANG_SLOT_STRING) {
    return api->MakeInt(api, -1);
  }
  size_t len = LangSlotStrLen(&args[1]);
  int64_t total = 0;
  for (int i = 0; i < 2; ++i) {
    LangSlot r = api->MakeVoid(api);
    api->Call(api, args[0], &args[1], 1, &r);
    if (r.type == LANG_SLOT_INT) {
      total += r.value.intVal;
    }
  }
  return api->MakeInt(api, total == static_cast<int64_t>(2 * len) ? 1 : 0);
}

// spawnWait(fn, n) -- spawn the ALang function on the parallel scheduler,
// park the calling coroutine, and return the child's result on resume. The
// completion wakes the parked caller (thread-safe, the same
// discipline the yield probe uses with a posted callback); the result slot
// is a borrow of the completion's own scope, consumed into the wait ctx
// before the unblock. The resume path delivers the result; faulted maps to
// -2. Blocking the caller is also what gives the child executor time under
// the single-executor form (a parked main hands the executor to the child).
struct SpawnWaitCtx {
  void *coro;
  int64_t result;
};

static void OnSpawnWaitDone(LangModuleApi *api, void *ctx, LangSlot *result, bool faulted) {
  auto *wc = static_cast<SpawnWaitCtx *>(ctx);
  wc->result = (!faulted && result != nullptr && result->type == LANG_SLOT_INT) ? result->value.intVal : -2;
  LangWakeOpts wakeOpts{};
  wakeOpts.structSize = sizeof(LangWakeOpts);
  wakeOpts.frame = wc->coro;
  wakeOpts.ioContext = wc;
  int delivered = LANG_WAKE_REJECTED;
  api->coro->Wake(api, &wakeOpts, &delivered);
}

static LangSlot ProbeSpawnWait(LangModuleApi *api, void *, const LangSlot *args, int argc) {
  if (api->coro->ResumeContext(api) != nullptr) {
    auto *wc = static_cast<SpawnWaitCtx *>(api->coro->ResumeContext(api));
    api->coro->SetResumeContext(api, nullptr);
    LangSlot out = api->MakeInt(api, wc->result);
    delete wc;
    return out;
  }
  if (argc < 2 || args[0].type != LANG_SLOT_FUNCTION || args[1].type != LANG_SLOT_INT) {
    return api->MakeInt(api, 0);
  }
  auto *wc = new SpawnWaitCtx{api->coro->Frame(api), 0};
  LangStatus st = api->Spawn(api, args[0], &args[1], 1, wc, OnSpawnWaitDone);
  if (st != LANG_OK) {
    delete wc;
    return api->MakeInt(api, 0);
  }
  {
    LangParkOpts parkOpts{};
    parkOpts.structSize = sizeof(LangParkOpts);
    parkOpts.ioContext = wc;
    int resumed = LANG_RESUMED;
    if (api->coro->Park(api, &parkOpts, &resumed) != LANG_OK) {
      delete wc;
      return api->MakeVoid(api);
    }
  }
  return api->MakeVoid(api);
}

// ===== Wrap / Unwrap / RemoveWrap probes (native data on objects) =====
//
// Payload for wrap bindings: a heap int whose finalize deletes it and bumps
// a process-wide counter, so an ALang guard can assert the run-once and the
// explicit-detach contracts through wrapFinalizeCount().

static int gWrapFinalizeCount = 0;

struct ProbeWrapPayload {
  int value;
};

// Two module-private tags: the addresses of distinct file-statics, so no
// other module's Unwrap can match them.
static uint64_t ProbeWrapTagA() {
  static const char tagStorage = 0;
  return reinterpret_cast<uint64_t>(&tagStorage);
}
static uint64_t ProbeWrapTagB() {
  static const char tagStorage = 0;
  return reinterpret_cast<uint64_t>(&tagStorage);
}

static void ProbeWrapFinalize(LangModuleApi *api, const LangWrapInfo *info) {
  (void)api;
  delete static_cast<ProbeWrapPayload *>(info->data);
  ++gWrapFinalizeCount;
}

// wrapNew() -> object bound under tag A (payload value 41, finalize set).
static LangSlot ProbeWrapNew(LangModuleApi *api, void *, const LangSlot *, int) {
  LangSlot obj = api->NewContainer(api, LANG_CONTAINER_NONE);
  if (obj.type != LANG_SLOT_OBJECT) {
    return api->MakeVoid(api);
  }
  auto *payload = new ProbeWrapPayload{41};
  LangWrapOpts opts{};
  opts.structSize = sizeof(LangWrapOpts);
  opts.data = payload;
  opts.tag = ProbeWrapTagA();
  opts.finalize = ProbeWrapFinalize;
  if (api->object->Wrap(api, obj, &opts) != LANG_OK) {
    delete payload;
    return api->MakeVoid(api);
  }
  return obj;
}

// wrapPeek(obj) -> the bound value under tag A, or -1 when unbound.
static LangSlot ProbeWrapPeek(LangModuleApi *api, void *, const LangSlot *args, int argc) {
  void *data = nullptr;
  if (argc < 1 || api->object->Unwrap(api, args[0], ProbeWrapTagA(), &data) != LANG_OK) {
    return api->MakeInt(api, -1);
  }
  return api->MakeInt(api, static_cast<ProbeWrapPayload *>(data)->value);
}

// wrapBump(obj) -> ++value under tag A; -1 when unbound.
static LangSlot ProbeWrapBump(LangModuleApi *api, void *, const LangSlot *args, int argc) {
  void *data = nullptr;
  if (argc < 1 || api->object->Unwrap(api, args[0], ProbeWrapTagA(), &data) != LANG_OK) {
    return api->MakeInt(api, -1);
  }
  return api->MakeInt(api, ++static_cast<ProbeWrapPayload *>(data)->value);
}

// wrapDoubleBind(obj) -> the status of a second Wrap under tag A
// (LANG_INVALID_ARG = 1 expected).
static LangSlot ProbeWrapDoubleBind(LangModuleApi *api, void *, const LangSlot *args, int argc) {
  if (argc < 1) {
    return api->MakeInt(api, -1);
  }
  LangWrapOpts opts{};
  opts.structSize = sizeof(LangWrapOpts);
  opts.tag = ProbeWrapTagA();
  return api->MakeInt(api, static_cast<int64_t>(api->object->Wrap(api, args[0], &opts)));
}

// wrapBindSecondTag(obj) -> bind under tag B (value 7, finalize set) and
// return both values as valueA * 100 + valueB (4107), or -1. Several tags
// coexist on one object.
static LangSlot ProbeWrapBindSecondTag(LangModuleApi *api, void *, const LangSlot *args, int argc) {
  if (argc < 1) {
    return api->MakeInt(api, -1);
  }
  auto *second = new ProbeWrapPayload{7};
  LangWrapOpts opts{};
  opts.structSize = sizeof(LangWrapOpts);
  opts.data = second;
  opts.tag = ProbeWrapTagB();
  opts.finalize = ProbeWrapFinalize;
  if (api->object->Wrap(api, args[0], &opts) != LANG_OK) {
    delete second;
    return api->MakeInt(api, -1);
  }
  void *a = nullptr;
  void *b = nullptr;
  if (api->object->Unwrap(api, args[0], ProbeWrapTagA(), &a) != LANG_OK ||
      api->object->Unwrap(api, args[0], ProbeWrapTagB(), &b) != LANG_OK) {
    return api->MakeInt(api, -1);
  }
  return api->MakeInt(api, static_cast<ProbeWrapPayload *>(a)->value * 100 + static_cast<ProbeWrapPayload *>(b)->value);
}

// wrapForeignTagPeek(obj) -> the status of an Unwrap under a tag the object
// does not carry (LANG_TYPE_ERROR = 2 expected; also the not-this-module's-
// handle answer).
static LangSlot ProbeWrapForeignTagPeek(LangModuleApi *api, void *, const LangSlot *args, int argc) {
  void *data = nullptr;
  if (argc < 1) {
    return api->MakeInt(api, -1);
  }
  return api->MakeInt(api, static_cast<int64_t>(api->object->Unwrap(api, args[0], ProbeWrapTagB(), &data)));
}

// wrapBadFlags() -> Wrap with flags != 0 (LANG_INVALID_ARG = 1 expected).
static LangSlot ProbeWrapBadFlags(LangModuleApi *api, void *, const LangSlot *, int) {
  LangSlot obj = api->NewContainer(api, LANG_CONTAINER_NONE);
  LangWrapOpts opts{};
  opts.structSize = sizeof(LangWrapOpts);
  opts.flags = 1;
  return api->MakeInt(api, static_cast<int64_t>(api->object->Wrap(api, obj, &opts)));
}

// wrapShortOpts() -> Wrap with a truncated opts struct (an older header's
// shape; LANG_INVALID_ARG = 1 expected).
static LangSlot ProbeWrapShortOpts(LangModuleApi *api, void *, const LangSlot *, int) {
  LangSlot obj = api->NewContainer(api, LANG_CONTAINER_NONE);
  struct ShortOpts {
    size_t structSize;
    void *data;
  } shortOpts{};
  shortOpts.structSize = sizeof(ShortOpts);
  return api->MakeInt(
    api, static_cast<int64_t>(api->object->Wrap(api, obj, reinterpret_cast<const LangWrapOpts *>(&shortOpts))));
}

// wrapFree(obj) -> RemoveWrap under tag A (the explicit-close analog), then
// delete the payload. Returns 1 when a binding was detached, 0 otherwise.
// The finalize counter must not move for this path.
static LangSlot ProbeWrapFree(LangModuleApi *api, void *, const LangSlot *args, int argc) {
  void *data = nullptr;
  if (argc < 1 || api->object->RemoveWrap(api, args[0], ProbeWrapTagA(), &data) != LANG_OK) {
    return api->MakeInt(api, 0);
  }
  delete static_cast<ProbeWrapPayload *>(data);
  return api->MakeInt(api, 1);
}

// wrapFinalizeCount() -> how many wrap finalize callbacks have run.
static LangSlot ProbeWrapFinalizeCount(LangModuleApi *api, void *, const LangSlot *, int) {
  return api->MakeInt(api, gWrapFinalizeCount);
}

// wrapOnPlainDict() -> the status of Wrap on a DICT container (LANG_OK = 0;
// the socket handle shape).
static LangSlot ProbeWrapOnPlainDict(LangModuleApi *api, void *, const LangSlot *, int) {
  LangSlot obj = api->NewContainer(api, LANG_CONTAINER_DICT);
  auto *payload = new ProbeWrapPayload{0};
  LangWrapOpts opts{};
  opts.structSize = sizeof(LangWrapOpts);
  opts.data = payload;
  opts.tag = ProbeWrapTagA();
  opts.finalize = ProbeWrapFinalize;
  const LangStatus st = api->object->Wrap(api, obj, &opts);
  if (st != LANG_OK) {
    delete payload;
  }
  return api->MakeInt(api, static_cast<int64_t>(st));
}

// parkNested() -> called inside a native call nested in an ALang callback:
// the Park must report LANG_EXCEPTION_PENDING (4) with a catchable
// RuntimeError, instead of the old C++-throw channel. Reached via callYielder
// below; the ALang guard catches the error and asserts its type.
static LangSlot ProbeParkNestedStatus(LangModuleApi *api, void *, const LangSlot *, int) {
  LangParkOpts opts{};
  opts.structSize = sizeof(LangParkOpts);
  int resumed = LANG_RESUMED;
  const LangStatus st = api->coro->Park(api, &opts, &resumed);
  return api->MakeInt(api, static_cast<int64_t>(st));
}

// parkBadFlags() -> Wrap-style flags validation on Park: LANG_INVALID_ARG.
static LangSlot ProbeParkBadFlags(LangModuleApi *api, void *, const LangSlot *, int) {
  LangParkOpts opts{};
  opts.structSize = sizeof(LangParkOpts);
  opts.flags = 1;
  int resumed = LANG_RESUMED;
  return api->MakeInt(api, static_cast<int64_t>(api->coro->Park(api, &opts, &resumed)));
}

// wakeNoContext() -> Wake without ioContext: LANG_INVALID_ARG.
static LangSlot ProbeWakeNoContext(LangModuleApi *api, void *, const LangSlot *, int) {
  LangWakeOpts opts{};
  opts.structSize = sizeof(LangWakeOpts);
  int delivered = LANG_WAKE_REJECTED;
  return api->MakeInt(api, static_cast<int64_t>(api->coro->Wake(api, &opts, &delivered)));
}

// wakeFrameFree(ctxValue) -> the frame-free Wake: wakes every coroutine
// parked on the context value the caller passes (an int here - no park can
// match it, so the delivered verdict is LANG_WAKE_DELIVERED with zero
// coroutines woken; the assertion point is that the entry accepts it).
static LangSlot ProbeWakeFrameFree(LangModuleApi *api, void *, const LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_INT) {
    return api->MakeInt(api, -1);
  }
  LangWakeOpts opts{};
  opts.structSize = sizeof(LangWakeOpts);
  opts.ioContext = reinterpret_cast<void *>(static_cast<uintptr_t>(args[0].value.intVal));
  int delivered = LANG_WAKE_REJECTED;
  const LangStatus st = api->coro->Wake(api, &opts, &delivered);
  return api->MakeInt(api, st == LANG_OK ? delivered : -static_cast<int64_t>(st));
}

// ========== entry guard, Import, CallEx, OnShutdown and class bindings ==========

// abiReady(tamper) -- 1 when the entry guard accepts the api struct. A
// nonzero tamper damages one part of a copy first: 1 = the core struct one
// byte short, 2 = another version, 3 = a missing table pointer, 4 = a table
// one byte short.
static LangSlot ProbeAbiReady(LangModuleApi *api, void *, const LangSlot *args, int argc) {
  const int tamper = (argc > 0 && args[0].type == LANG_SLOT_INT) ? static_cast<int>(args[0].value.intVal) : 0;
  if (tamper == 0) {
    return api->MakeInt(api, LangModuleAbiReady(api) ? 1 : 0);
  }
  LangModuleApi copy = *api;
  LangCoroApi shortCoro = *api->coro;
  shortCoro.structSize -= 1;
  switch (tamper) {
    case 1: {
      copy.structSize -= 1;
      break;
    }
    case 2: {
      copy.version += 1;
      break;
    }
    case 3: {
      copy.object = nullptr;
      break;
    }
    default: {
      copy.coro = &shortCoro;
      break;
    }
  }
  return api->MakeInt(api, LangModuleAbiReady(&copy) ? 1 : 0);
}

static bool IsStringArg(const LangSlot &arg) { return arg.type == LANG_SLOT_STRING && arg.value.strVal != nullptr; }

// importModule(name) -- the status of Import for the named module.
static LangSlot ProbeImport(LangModuleApi *api, void *, const LangSlot *args, int argc) {
  if (argc < 1 || !IsStringArg(args[0])) {
    RaiseErr(api, "TypeError", "importModule requires a module name string");
    return api->MakeVoid(api);
  }
  LangSlot ns = api->MakeVoid(api);
  const LangStatus st = api->vm->Import(api, args[0].value.strVal, &ns);
  if (st != LANG_OK) {
    // The status carries the verdict; the report is consumed here so the
    // boundary does not raise it a second time.
    api->PendingError(api, nullptr);
  }
  return api->MakeInt(api, st);
}

// importPendingType() -- the type name of the report a failed Import leaves
// pending, or an empty string when nothing is pending.
static LangSlot ProbeImportPendingType(LangModuleApi *api, void *, const LangSlot *, int) {
  LangSlot ns = api->MakeVoid(api);
  api->vm->Import(api, "no_such_module_for_the_probe", &ns);
  LangErrorInfo info;
  LANG_STRUCT_INIT(info);
  if (!api->PendingError(api, &info)) {
    return api->MakeString(api, "", 0);
  }
  const char *typeName = info.typeName != nullptr ? info.typeName : "";
  return api->MakeString(api, typeName, strlen(typeName));
}

// importGet(name, key) -- Import followed by Get: the export itself.
static LangSlot ProbeImportGet(LangModuleApi *api, void *, const LangSlot *args, int argc) {
  if (argc < 2 || !IsStringArg(args[0]) || !IsStringArg(args[1])) {
    RaiseErr(api, "TypeError", "importGet requires a module name and an export name");
    return api->MakeVoid(api);
  }
  LangSlot ns = api->MakeVoid(api);
  if (api->vm->Import(api, args[0].value.strVal, &ns) != LANG_OK) {
    return api->MakeVoid(api);
  }
  return api->Get(api, ns, args[1], LANG_READ_HAND_OUT);
}

// importCall(name, key, arg) -- Import, Get, then Call with one argument.
static LangSlot ProbeImportCall(LangModuleApi *api, void *, const LangSlot *args, int argc) {
  if (argc < 3 || !IsStringArg(args[0]) || !IsStringArg(args[1])) {
    RaiseErr(api, "TypeError", "importCall requires a module name, an export name and an argument");
    return api->MakeVoid(api);
  }
  LangSlot ns = api->MakeVoid(api);
  if (api->vm->Import(api, args[0].value.strVal, &ns) != LANG_OK) {
    return api->MakeVoid(api);
  }
  LangSlot fn = api->Get(api, ns, args[1], LANG_READ_HAND_OUT);
  LangSlot out = api->MakeVoid(api);
  const LangStatus st = api->Call(api, fn, &args[2], 1, &out);
  return st == LANG_OK ? out : api->MakeInt(api, -100 - static_cast<int>(st));
}

// receiverTag() -- the native callee of the receiver probes: the tag
// attribute of the receiver, -1 when the call has no receiver object, -2
// when the receiver carries no integer tag.
static LangSlot ProbeReceiverTag(LangModuleApi *api, void *, const LangSlot *, int) {
  const LangSlot receiver = api->Receiver(api);
  if (receiver.type != LANG_SLOT_OBJECT) {
    return api->MakeInt(api, -1);
  }
  const LangSlot tag = api->Get(api, receiver, api->MakeString(api, "tag", 3), LANG_READ_HAND_OUT);
  return tag.type == LANG_SLOT_INT ? tag : api->MakeInt(api, -2);
}

// callWithReceiver(fn, obj) -- CallEx with obj as the receiver of the
// native callee.
static LangSlot ProbeCallWithReceiver(LangModuleApi *api, void *, const LangSlot *args, int argc) {
  if (argc < 2 || args[0].type != LANG_SLOT_FUNCTION || args[1].type != LANG_SLOT_OBJECT) {
    RaiseErr(api, "TypeError", "callWithReceiver requires a function and an object");
    return api->MakeVoid(api);
  }
  LangCallOpts opts;
  LANG_STRUCT_INIT(opts);
  opts.receiver = args[1];
  LangSlot out = api->MakeVoid(api);
  const LangStatus st = api->CallEx(api, args[0], nullptr, 0, &opts, &out);
  return st == LANG_OK ? out : api->MakeInt(api, -100 - static_cast<int>(st));
}

// callWithoutReceiver(fn) -- Call: the callee runs without a receiver.
static LangSlot ProbeCallWithoutReceiver(LangModuleApi *api, void *, const LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_FUNCTION) {
    RaiseErr(api, "TypeError", "callWithoutReceiver requires a function");
    return api->MakeVoid(api);
  }
  LangSlot out = api->MakeVoid(api);
  const LangStatus st = api->Call(api, args[0], nullptr, 0, &out);
  return st == LANG_OK ? out : api->MakeInt(api, -100 - static_cast<int>(st));
}

static const char *const kSecondNamedC[] = {nullptr, "c"};
static const char *const kUnknownParameter[] = {"noSuchParameter"};

// callKeyword(fn) -- CallEx of fn(1, c = 3): a positional argument fills the
// parameter at its own index, a named one the parameter of that name.
static LangSlot ProbeCallKeyword(LangModuleApi *api, void *, const LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_FUNCTION) {
    RaiseErr(api, "TypeError", "callKeyword requires a function");
    return api->MakeVoid(api);
  }
  LangSlot callArgs[2] = {api->MakeInt(api, 1), api->MakeInt(api, 3)};
  LangCallOpts opts;
  LANG_STRUCT_INIT(opts);
  opts.argNames = kSecondNamedC;
  opts.nameCount = 2;
  LangSlot out = api->MakeVoid(api);
  const LangStatus st = api->CallEx(api, args[0], callArgs, 2, &opts, &out);
  return st == LANG_OK ? out : api->MakeInt(api, -100 - static_cast<int>(st));
}

// callKeywordStatus(fn) -- 0 when CallEx accepted a keyword call naming a
// parameter the callee does not declare (never expected), 1 when it reported
// a pending TypeError for that name, 2 for any other outcome. The report is
// consumed here so the call boundary does not raise it.
static LangSlot ProbeCallKeywordStatus(LangModuleApi *api, void *, const LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_FUNCTION) {
    RaiseErr(api, "TypeError", "callKeywordStatus requires a function");
    return api->MakeVoid(api);
  }
  LangSlot callArgs[1] = {api->MakeInt(api, 3)};
  LangCallOpts opts;
  LANG_STRUCT_INIT(opts);
  opts.argNames = kUnknownParameter;
  opts.nameCount = 1;
  LangSlot out = api->MakeVoid(api);
  const LangStatus st = api->CallEx(api, args[0], callArgs, 1, &opts, &out);
  if (st == LANG_OK) {
    return api->MakeInt(api, 0);
  }
  LangErrorInfo info;
  LANG_STRUCT_INIT(info);
  const bool pending = api->PendingError(api, &info);
  const bool typeError = pending && info.typeName != nullptr && strcmp(info.typeName, "TypeError") == 0;
  return api->MakeInt(api, (st == LANG_EXCEPTION_PENDING && typeError) ? 1 : 2);
}

// Appends one line to a file when the VM shuts down.
struct ShutdownAppendCtx {
  std::string path;
  std::string line;
  int id;
};
static std::vector<ShutdownAppendCtx *> g_shutdownCtxs;

static void ShutdownAppend(LangModuleApi *, void *ctx) {
  auto *append = static_cast<ShutdownAppendCtx *>(ctx);
  // Binary mode: the CRT's text mode turns the line's "\n" into "\r\n" on
  // Windows, and the guard reads the file back with a "\n" split.
  if (FILE *file = std::fopen(append->path.c_str(), "ab")) {
    std::fputs((append->line + "\n").c_str(), file);
    std::fclose(file);
  }
  g_shutdownCtxs[static_cast<size_t>(append->id)] = nullptr;
  delete append;
}

// onShutdownAppend(path, line) -- registers an append callback; returns its
// registration id.
static LangSlot ProbeOnShutdownAppend(LangModuleApi *api, void *, const LangSlot *args, int argc) {
  if (argc < 2 || !IsStringArg(args[0]) || !IsStringArg(args[1])) {
    RaiseErr(api, "TypeError", "onShutdownAppend requires a path and a line");
    return api->MakeVoid(api);
  }
  auto *ctx =
    new ShutdownAppendCtx{args[0].value.strVal, args[1].value.strVal, static_cast<int>(g_shutdownCtxs.size())};
  g_shutdownCtxs.push_back(ctx);
  api->vm->OnShutdown(api, ShutdownAppend, ctx);
  return api->MakeInt(api, ctx->id);
}

// onShutdownCancel(id) -- cancels the registration of that id; returns 1
// when it existed.
static LangSlot ProbeOnShutdownCancel(LangModuleApi *api, void *, const LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_INT) {
    return api->MakeInt(api, 0);
  }
  const size_t id = static_cast<size_t>(args[0].value.intVal);
  if (args[0].value.intVal < 0 || id >= g_shutdownCtxs.size() || g_shutdownCtxs[id] == nullptr) {
    return api->MakeInt(api, 0);
  }
  api->vm->OnShutdown(api, nullptr, g_shutdownCtxs[id]);
  delete g_shutdownCtxs[id];
  g_shutdownCtxs[id] = nullptr;
  return api->MakeInt(api, 1);
}

// ========== native bindings on ALang classes ==========
static const uint64_t kPointTag = 0x504f494e54ULL;
static int g_pointConstructorCalls = 0;
static bool g_failNextPointConstructor = false;

static LangSlot PointAttr(LangModuleApi *api, const LangSlot &receiver, const char *name) {
  return api->Get(api, receiver, api->MakeString(api, name, strlen(name)), LANG_READ_HAND_OUT);
}

// area() -- x * y of the receiver.
static LangSlot PointArea(LangModuleApi *api, void *, const LangSlot *, int) {
  const LangSlot x = PointAttr(api, api->Receiver(api), "x");
  const LangSlot y = PointAttr(api, api->Receiver(api), "y");
  if (x.type != LANG_SLOT_INT || y.type != LANG_SLOT_INT) {
    RaiseErr(api, "TypeError", "area needs integer x and y");
    return api->MakeVoid(api);
  }
  return api->MakeInt(api, x.value.intVal * y.value.intVal);
}

static const char *const kPointDescribeArgs[] = {"y"};

// describe(y = void) -- "Point(x, y)"; a named y replaces the attribute.
static LangSlot PointDescribe(LangModuleApi *api, void *, const LangSlot *args, int argc) {
  const LangSlot receiver = api->Receiver(api);
  const LangSlot x = PointAttr(api, receiver, "x");
  const LangSlot y = PointAttr(api, receiver, "y");
  if (x.type != LANG_SLOT_INT || y.type != LANG_SLOT_INT) {
    RaiseErr(api, "TypeError", "describe needs integer x and y");
    return api->MakeVoid(api);
  }
  const int64_t shownY = (argc > 0 && args[0].type == LANG_SLOT_INT) ? args[0].value.intVal : y.value.intVal;
  char text[64];
  const int len = std::snprintf(text, sizeof(text), "Point(%lld, %lld)", static_cast<long long>(x.value.intVal),
                                static_cast<long long>(shownY));
  return api->MakeString(api, text, static_cast<size_t>(len > 0 ? len : 0));
}

static void PointPayloadFree(LangModuleApi *, const LangWrapInfo *info) { delete static_cast<int *>(info->data); }

// Constructor of the bound class: validates the attributes and attaches the
// native payload of the instance.
static LangSlot PointConstructor(LangModuleApi *api, void *, const LangSlot *, int) {
  ++g_pointConstructorCalls;
  const LangSlot receiver = api->Receiver(api);
  if (g_failNextPointConstructor) {
    g_failNextPointConstructor = false;
    RaiseErr(api, "ValueError", "the point constructor rejected this point");
    return api->MakeVoid(api);
  }
  const LangSlot x = PointAttr(api, receiver, "x");
  const LangSlot y = PointAttr(api, receiver, "y");
  if (x.type != LANG_SLOT_INT || y.type != LANG_SLOT_INT) {
    RaiseErr(api, "TypeError", "point coordinates must be integers");
    return api->MakeVoid(api);
  }
  auto *payload = new int(static_cast<int>(x.value.intVal * 10 + y.value.intVal));
  LangWrapOpts opts;
  LANG_STRUCT_INIT(opts);
  opts.data = payload;
  opts.tag = kPointTag;
  opts.finalize = PointPayloadFree;
  if (api->object->Wrap(api, receiver, &opts) != LANG_OK) {
    delete payload;
    RaiseErr(api, "RuntimeError", "the point payload could not be attached");
  }
  return api->MakeVoid(api);
}

static const LangFunctionReg kPointAreaRow = LANG_FUNC("area", PointArea, nullptr, 0, nullptr);
static const LangFunctionReg kPointDescribeRow = LANG_FUNC("describe", PointDescribe, nullptr, 1, kPointDescribeArgs);
static const LangFunctionReg kPointConstructorRow = LANG_FUNC("point", PointConstructor, nullptr, 0, nullptr);

// bindPointMethods(cls) -- the status of binding area and describe to the
// class.
static LangSlot ProbeBindPointMethods(LangModuleApi *api, void *, const LangSlot *args, int argc) {
  if (argc < 1) {
    return api->MakeInt(api, LANG_INVALID_ARG);
  }
  LangStatus st = api->object->BindMethod(api, args[0], &kPointAreaRow);
  if (st == LANG_OK) {
    st = api->object->BindMethod(api, args[0], &kPointDescribeRow);
  }
  return api->MakeInt(api, st);
}

// bindPointConstructor(cls) -- the status of binding the constructor.
static LangSlot ProbeBindPointConstructor(LangModuleApi *api, void *, const LangSlot *args, int argc) {
  if (argc < 1) {
    return api->MakeInt(api, LANG_INVALID_ARG);
  }
  return api->MakeInt(api, api->object->BindConstructor(api, args[0], &kPointConstructorRow));
}

// pointPayload(obj) -- the payload the constructor attached, -1 when the
// object carries none.
static LangSlot ProbePointPayload(LangModuleApi *api, void *, const LangSlot *args, int argc) {
  void *payload = nullptr;
  if (argc < 1 || api->object->Unwrap(api, args[0], kPointTag, &payload) != LANG_OK) {
    return api->MakeInt(api, -1);
  }
  return api->MakeInt(api, *static_cast<int *>(payload));
}

// pointConstructorCalls() -- how many times the bound constructor ran.
static LangSlot ProbePointConstructorCalls(LangModuleApi *api, void *, const LangSlot *, int) {
  return api->MakeInt(api, g_pointConstructorCalls);
}

// pointFailNextConstructor() -- the next construction fails in the
// constructor.
static LangSlot ProbePointFailNextConstructor(LangModuleApi *api, void *, const LangSlot *, int) {
  g_failNextPointConstructor = true;
  return api->MakeVoid(api);
}

static const LangFunctionReg kApiProbeModFunctions[] = {
  LANG_FUNC("statusPlain", ProbeStatusPlain, nullptr, 0, nullptr),
  LANG_FUNC("statusTyped", ProbeStatusTyped, nullptr, 0, nullptr),
  LANG_FUNC("statusClean", ProbeStatusClean, nullptr, 0, nullptr),
  LANG_FUNC("version", ProbeVersion, nullptr, 0, nullptr),
  LANG_FUNC("structSizesMatch", ProbeStructSizesMatch, nullptr, 0, nullptr),
  LANG_FUNC("retArgString", ProbeRetArgString, nullptr, 1, nullptr),
  LANG_FUNC("retArgBytes", ProbeRetArgBytes, nullptr, 1, nullptr),
  LANG_FUNC("retArgFunction", ProbeRetArgFunction, nullptr, 1, nullptr),
  LANG_FUNC("makeUnconsumed", ProbeMakeUnconsumed, nullptr, 0, nullptr),
  LANG_FUNC("objRoundtrip", ProbeObjRoundtrip, nullptr, 0, nullptr),
  LANG_FUNC("listConsume", ProbeListConsume, nullptr, 1, nullptr),
  LANG_FUNC("dictPutInto", ProbeDictPutInto, nullptr, 1, nullptr),
  LANG_FUNC("setAddInto", ProbeSetAddInto, nullptr, 1, nullptr),
  LANG_FUNC("listReadSum", ProbeListReadSum, nullptr, 1, nullptr),
  LANG_FUNC("listGetAt", ProbeListGetAt, nullptr, 2, nullptr),
  LANG_FUNC("listIterChild", ProbeListIterChild, nullptr, 1, nullptr),
  LANG_FUNC("dictIterChild", ProbeDictIterChild, nullptr, 2, nullptr),
  LANG_FUNC("dictGetAttr", ProbeDictGetAttr, nullptr, 2, nullptr),
  LANG_FUNC("sumArgs", ProbeSumArgs, nullptr, -1, nullptr),
  LANG_FUNC("weightedSumArgs", ProbeWeightedSumArgs, nullptr, -1, nullptr),
  LANG_FUNC("raisePlain", ProbeRaisePlain, nullptr, 0, nullptr),
  LANG_FUNC("raiseTyped", ProbeRaiseTyped, nullptr, 0, nullptr),
  LANG_FUNC("raiseEx", ProbeRaiseEx, nullptr, 0, nullptr),
  LANG_FUNC("raiseLongAttr", ProbeRaiseLongAttr, nullptr, 0, nullptr),
  LANG_FUNC("pendingAttrName", ProbePendingAttrName, nullptr, 1, nullptr),
  LANG_FUNC("callThrowing", ProbeCallThrowing, nullptr, 2, nullptr),
  LANG_FUNC("retainRelease", ProbeRetainRelease, nullptr, 1, nullptr),
  LANG_FUNC("retainNullOut", ProbeRetainNullOut, nullptr, 1, nullptr),
  LANG_FUNC("callCb", ProbeCallCb, nullptr, 1, nullptr),
  LANG_FUNC("cbIntoGcChurn", ProbeCbIntoGcChurn, nullptr, 1, nullptr),
  LANG_FUNC("holdObject", ProbeHoldObject, nullptr, 0, nullptr),
  LANG_FUNC("ensureModule", ProbeEnsureModule, nullptr, 1, nullptr),
  LANG_FUNC("dictIterStop", ProbeDictIterStop, nullptr, 0, nullptr),
  LANG_FUNC("listIterStop", ProbeListIterStop, nullptr, 0, nullptr),
  LANG_FUNC("setIterStop", ProbeSetIterStop, nullptr, 0, nullptr),
  LANG_FUNC("iterVisitsAll", ProbeIterVisitsAll, nullptr, 0, nullptr),
  LANG_FUNC("callFnNegativeArgc", ProbeCallFnNegativeArgc, nullptr, 1, nullptr),
  LANG_FUNC("registerProbeName", ProbeRegisterProbeName, nullptr, 0, nullptr),
  LANG_FUNC("registerEmptyName", ProbeRegisterEmptyName, nullptr, 0, nullptr),
  LANG_FUNC("registerDupName", ProbeRegisterDupName, nullptr, 0, nullptr),
  LANG_FUNC("registerAtomicTable", ProbeRegisterAtomicTable, nullptr, 0, nullptr),
  LANG_FUNC("atomicProbeRegistered", ProbeAtomicProbeRegistered, nullptr, 0, nullptr),
  LANG_FUNC("callModuleSameArray", ProbeCallModuleSameArray, nullptr, 0, nullptr),
  LANG_FUNC("freeFunctionAfterSetAttr", ProbeFreeFunctionAfterSetAttr, nullptr, 1, nullptr),
  LANG_FUNC("heldAttr", ProbeHeldAttr, nullptr, 0, nullptr),
  LANG_FUNC("releaseHeld", ProbeReleaseHeld, nullptr, 0, nullptr),
  LANG_FUNC("readFields", ProbeReadFields, nullptr, 1, nullptr),
  LANG_FUNC("yieldProbe", ProbeYieldProbe, nullptr, 0, nullptr),
  LANG_FUNC("callYielder", ProbeCallYielder, nullptr, 1, nullptr),
  LANG_FUNC("makeIter", ProbeMakeIter, nullptr, 1, nullptr),
  LANG_FUNC("iterDestroyed", ProbeIterDestroyed, nullptr, 0, nullptr),
  LANG_FUNC("scopeBatch", ProbeScopeBatch, nullptr, 1, nullptr),
  LANG_FUNC("scopeNested", ProbeScopeNested, nullptr, 0, nullptr),
  LANG_FUNC("retainStringCrossCall", ProbeRetainStringCrossCall, nullptr, 1, nullptr),
  LANG_FUNC("readRetainedString", ProbeReadRetainedString, nullptr, 0, nullptr),
  LANG_FUNC("releaseRetainedString", ProbeReleaseRetainedString, nullptr, 0, nullptr),
  LANG_FUNC("callSameStringTwice", ProbeCallSameStringTwice, nullptr, 2, nullptr),
  LANG_FUNC("spawnWait", ProbeSpawnWait, nullptr, 2, nullptr),
  LANG_FUNC("wrapNew", ProbeWrapNew, nullptr, 0, nullptr),
  LANG_FUNC("wrapPeek", ProbeWrapPeek, nullptr, 1, nullptr),
  LANG_FUNC("wrapBump", ProbeWrapBump, nullptr, 1, nullptr),
  LANG_FUNC("wrapDoubleBind", ProbeWrapDoubleBind, nullptr, 1, nullptr),
  LANG_FUNC("wrapBindSecondTag", ProbeWrapBindSecondTag, nullptr, 1, nullptr),
  LANG_FUNC("wrapForeignTagPeek", ProbeWrapForeignTagPeek, nullptr, 1, nullptr),
  LANG_FUNC("wrapBadFlags", ProbeWrapBadFlags, nullptr, 0, nullptr),
  LANG_FUNC("wrapShortOpts", ProbeWrapShortOpts, nullptr, 0, nullptr),
  LANG_FUNC("wrapFree", ProbeWrapFree, nullptr, 1, nullptr),
  LANG_FUNC("wrapFinalizeCount", ProbeWrapFinalizeCount, nullptr, 0, nullptr),
  LANG_FUNC("wrapOnPlainDict", ProbeWrapOnPlainDict, nullptr, 0, nullptr),
  LANG_FUNC("parkNestedStatus", ProbeParkNestedStatus, nullptr, 0, nullptr),
  LANG_FUNC("parkBadFlags", ProbeParkBadFlags, nullptr, 0, nullptr),
  LANG_FUNC("wakeNoContext", ProbeWakeNoContext, nullptr, 0, nullptr),
  LANG_FUNC("wakeFrameFree", ProbeWakeFrameFree, nullptr, 1, nullptr),
  LANG_FUNC("abiReady", ProbeAbiReady, nullptr, 1, nullptr),
  LANG_FUNC("importModule", ProbeImport, nullptr, 1, nullptr),
  LANG_FUNC("importPendingType", ProbeImportPendingType, nullptr, 0, nullptr),
  LANG_FUNC("importGet", ProbeImportGet, nullptr, 2, nullptr),
  LANG_FUNC("importCall", ProbeImportCall, nullptr, 3, nullptr),
  LANG_FUNC("receiverTag", ProbeReceiverTag, nullptr, 0, nullptr),
  LANG_FUNC("callWithReceiver", ProbeCallWithReceiver, nullptr, 2, nullptr),
  LANG_FUNC("callWithoutReceiver", ProbeCallWithoutReceiver, nullptr, 1, nullptr),
  LANG_FUNC("callKeyword", ProbeCallKeyword, nullptr, 1, nullptr),
  LANG_FUNC("callKeywordStatus", ProbeCallKeywordStatus, nullptr, 1, nullptr),
  LANG_FUNC("onShutdownAppend", ProbeOnShutdownAppend, nullptr, 2, nullptr),
  LANG_FUNC("onShutdownCancel", ProbeOnShutdownCancel, nullptr, 1, nullptr),
  LANG_FUNC("bindPointMethods", ProbeBindPointMethods, nullptr, 1, nullptr),
  LANG_FUNC("bindPointConstructor", ProbeBindPointConstructor, nullptr, 1, nullptr),
  LANG_FUNC("pointPayload", ProbePointPayload, nullptr, 1, nullptr),
  LANG_FUNC("pointConstructorCalls", ProbePointConstructorCalls, nullptr, 0, nullptr),
  LANG_FUNC("pointFailNextConstructor", ProbePointFailNextConstructor, nullptr, 0, nullptr),
  LANG_FUNC_END,
};

static int ModuleInit(LangModuleApi *api) {
  if (LANG_REGISTER_FUNCTIONS(api, kApiProbeModFunctions)) {
    return 1;
  }

  return 0;
}

LANG_MODULE_ENTRY(ModuleInit);
