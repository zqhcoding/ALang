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

#include <cstring>
#include <string>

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

// Borrows a raw Object pointer as a container slot for the Get/Set protocol
// entries. The container argument is never consumed, so no pin is taken.
static LangSlot ObjSlot(void *obj) {
  LangSlot s{};
  s.type = LANG_SLOT_OBJECT;
  s.value.objVal = obj;
  return s;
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
  api->Coro(api)->Wake(api, &wakeOpts, &delivered);
  api->Loop(api)->Stop(api);
}

static LangSlot ProbeVersion(LangModuleApi *api, void *, const LangSlot *, int) {
  return api->MakeInt(api, api->version);
}

// structSizesMatch() -- 1 when the structSize the VM reported for the core
// table and for every domain table equals the size of the same type in this
// module's copy of the header (the module and the VM come from one checkout).
static LangSlot ProbeStructSizesMatch(LangModuleApi *api, void *, const LangSlot *, int) {
  const bool coreOk = api->structSize == sizeof(LangModuleApi);
  const bool coroOk = api->Coro(api)->structSize == sizeof(LangCoroApi);
  const bool debugOk = api->Debug(api)->structSize == sizeof(LangDebugApi);
  const bool vmOk = api->Vm(api)->structSize == sizeof(LangVmApi);
  const bool loopOk = api->Loop(api)->structSize == sizeof(LangLoopApi);
  return api->MakeBool(api, coreOk && coroOk && debugOk && vmOk && loopOk ? 1 : 0);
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
  api->Set(api, ObjSlot(obj.value.objVal), api->MakeString(api, "name", strlen("name")), MkStr(api, "probe"),
           LANG_SET_PUT);
  api->Set(api, ObjSlot(obj.value.objVal), api->MakeString(api, "age", strlen("age")), api->MakeInt(api, 33),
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
    LangSlot r = api->Call(api, fn, &arg, 1);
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
  LangSlot r = api->Call(api, fn, &arg, 1);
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
  LangSlot parseFn{};
  api->GetExport(api, "json", "parse", &parseFn);
  LangSlot r1 = api->Call(api, parseFn, callArgs, 1);
  LangSlot r2 = api->Call(api, parseFn, callArgs, 1);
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
  api->Set(api, ObjSlot(obj.value.objVal), api->MakeString(api, "cb", strlen("cb")), args[0], LANG_SET_PUT);
  api->Release(api, args[0]);
  api->Release(api, args[0]);
  return api->MakeVoid(api);
}

static LangSlot ProbeEnsureModule(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    RaiseErr(api, "TypeError", "ensureModule requires a module name string");
    return api->MakeVoid(api);
  }
  // The on-demand load now lives in GetExport; loading without naming an
  // export is spelled as looking up any known function of the module.
  LangSlot fn{};
  LangStatus st = api->GetExport(api, args[0].value.strVal, "parse", &fn);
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
  return api->Get(api, ObjSlot(args[0].value.objVal),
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
  api->Call(api, fn, nullptr, -1);
  api->Release(api, fn);
  return api->MakeVoid(api);
}

static LangSlot ProbeStatusPlain(LangModuleApi *api, void *, const LangSlot *, int);

// callFnBadName: registering an empty function name must raise, and a
// duplicate registration of an existing name must raise too (no silent
// overwrite). The duplicate leg targets the probe module's own namespace
// (registerProbeName is registered above), driven from the script.
static const LangFunctionReg kProbeEmptyNameReg[] = {
  {"", ProbeStatusPlain, nullptr, 0, nullptr},
  {nullptr, nullptr, nullptr, 0, nullptr},
};

static const LangFunctionReg kProbeDupNameReg[] = {
  {"registerProbeName", ProbeStatusPlain, nullptr, 0, nullptr},
  {nullptr, nullptr, nullptr, 0, nullptr},
};

static LangSlot ProbeRegisterEmptyName(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)args;
  (void)argc;
  api->RegisterFunctions(api, kProbeEmptyNameReg);
  return api->MakeVoid(api);
}

static LangSlot ProbeRegisterDupName(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)args;
  (void)argc;
  api->RegisterFunctions(api, kProbeDupNameReg);
  return api->MakeVoid(api);
}

static LangSlot ProbeRegisterProbeName(LangModuleApi *api, void *, const LangSlot *, int) {
  return api->MakeInt(api, 7);
}

static LangSlot ProbeHoldObject(LangModuleApi *api, void *, const LangSlot *, int) {
  LangSlot obj = api->NewContainer(api, LANG_CONTAINER_NONE);
  api->Set(api, ObjSlot(obj.value.objVal), api->MakeString(api, "tag", strlen("tag")), MkStr(api, "held"),
           LANG_SET_PUT);
  g_heldObject = obj.value.objVal;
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
  void *obj = args[0].value.objVal;
  const char *names[] = {"r", "g", "b", "kind", "label", "missing", "dyn"};
  LangSlot d = api->NewContainer(api, LANG_CONTAINER_DICT);
  for (const char *name : names) {
    LangSlot v = api->Get(api, ObjSlot(obj), api->MakeString(api, name, strlen(name)), LANG_READ_HAND_OUT);
    LangSlot k = MkStr(api, name);
    api->Set(api, d, k, v, LANG_SET_PUT);
  }
  return d;
}

static LangSlot ProbeHeldAttr(LangModuleApi *api, void *, const LangSlot *, int) {
  if (g_heldObject == nullptr) {
    return api->MakeVoid(api);
  }
  return api->Get(api, ObjSlot(g_heldObject), api->MakeString(api, "tag", strlen("tag")), LANG_READ_HAND_OUT);
}

static LangSlot ProbeReleaseHeld(LangModuleApi *api, void *, const LangSlot *, int) {
  if (g_heldObject == nullptr) {
    return api->MakeVoid(api);
  }
  LangSlot obj;
  obj.type = LANG_SLOT_OBJECT;
  obj.value.objVal = g_heldObject;
  g_heldObject = nullptr;
  // Deref gives up the module-owned pin and hands back a call-scope borrow:
  // the returned slot's conversion takes the VM's own reference.
  LangSlot borrow{};
  api->Deref(api, obj, &borrow);
  return borrow;
}

static LangSlot ProbeYieldProbe(LangModuleApi *api, void *, const LangSlot *, int) {
  if (api->Coro(api)->ResumeContext(api) != nullptr) {
    auto *ctx = static_cast<YieldCtx *>(api->Coro(api)->ResumeContext(api));
    delete ctx;
    return api->MakeInt(api, 777);
  }
  auto *ctx = new YieldCtx{api->Coro(api)->Frame(api)};
  api->Loop(api)->Post(api, OnProbeYieldUnblock, ctx);
  // A nested-block refusal reports through the status channel before the
  // resume ever delivered ctx back (the posted callback's Wake is then
  // rejected), so the ctx would leak without the release here.
  {
    LangParkOpts parkOpts{};
    parkOpts.structSize = sizeof(LangParkOpts);
    parkOpts.ioContext = ctx;
    int resumed = LANG_RESUMED;
    if (api->Coro(api)->Park(api, &parkOpts, &resumed) != LANG_OK) {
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
  // Call propagates the callback's RuntimeError as a C++ exception,
  // which bypasses the call-end sweep - FreeFunction must run on the throw
  // path too (ownership rules).
  LangSlot r;
  try {
    r = api->Call(api, fn, nullptr, 0);
  } catch (...) {
    api->Release(api, fn);
    throw;
  }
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
    LangSlot r = api->Call(api, args[0], &args[1], 1);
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
  api->Coro(api)->Wake(api, &wakeOpts, &delivered);
}

static LangSlot ProbeSpawnWait(LangModuleApi *api, void *, const LangSlot *args, int argc) {
  if (api->Coro(api)->ResumeContext(api) != nullptr) {
    auto *wc = static_cast<SpawnWaitCtx *>(api->Coro(api)->ResumeContext(api));
    api->Coro(api)->SetResumeContext(api, nullptr);
    LangSlot out = api->MakeInt(api, wc->result);
    delete wc;
    return out;
  }
  if (argc < 2 || args[0].type != LANG_SLOT_FUNCTION || args[1].type != LANG_SLOT_INT) {
    return api->MakeInt(api, 0);
  }
  auto *wc = new SpawnWaitCtx{api->Coro(api)->Frame(api), 0};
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
    if (api->Coro(api)->Park(api, &parkOpts, &resumed) != LANG_OK) {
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
  if (api->Vm(api)->Wrap(api, obj, &opts) != LANG_OK) {
    delete payload;
    return api->MakeVoid(api);
  }
  return obj;
}

// wrapPeek(obj) -> the bound value under tag A, or -1 when unbound.
static LangSlot ProbeWrapPeek(LangModuleApi *api, void *, const LangSlot *args, int argc) {
  void *data = nullptr;
  if (argc < 1 || api->Vm(api)->Unwrap(api, args[0], ProbeWrapTagA(), &data) != LANG_OK) {
    return api->MakeInt(api, -1);
  }
  return api->MakeInt(api, static_cast<ProbeWrapPayload *>(data)->value);
}

// wrapBump(obj) -> ++value under tag A; -1 when unbound.
static LangSlot ProbeWrapBump(LangModuleApi *api, void *, const LangSlot *args, int argc) {
  void *data = nullptr;
  if (argc < 1 || api->Vm(api)->Unwrap(api, args[0], ProbeWrapTagA(), &data) != LANG_OK) {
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
  return api->MakeInt(api, static_cast<int64_t>(api->Vm(api)->Wrap(api, args[0], &opts)));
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
  if (api->Vm(api)->Wrap(api, args[0], &opts) != LANG_OK) {
    delete second;
    return api->MakeInt(api, -1);
  }
  void *a = nullptr;
  void *b = nullptr;
  if (api->Vm(api)->Unwrap(api, args[0], ProbeWrapTagA(), &a) != LANG_OK ||
      api->Vm(api)->Unwrap(api, args[0], ProbeWrapTagB(), &b) != LANG_OK) {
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
  return api->MakeInt(api, static_cast<int64_t>(api->Vm(api)->Unwrap(api, args[0], ProbeWrapTagB(), &data)));
}

// wrapBadFlags() -> Wrap with flags != 0 (LANG_INVALID_ARG = 1 expected).
static LangSlot ProbeWrapBadFlags(LangModuleApi *api, void *, const LangSlot *, int) {
  LangSlot obj = api->NewContainer(api, LANG_CONTAINER_NONE);
  LangWrapOpts opts{};
  opts.structSize = sizeof(LangWrapOpts);
  opts.flags = 1;
  return api->MakeInt(api, static_cast<int64_t>(api->Vm(api)->Wrap(api, obj, &opts)));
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
    api, static_cast<int64_t>(api->Vm(api)->Wrap(api, obj, reinterpret_cast<const LangWrapOpts *>(&shortOpts))));
}

// wrapFree(obj) -> RemoveWrap under tag A (the explicit-close analog), then
// delete the payload. Returns 1 when a binding was detached, 0 otherwise.
// The finalize counter must not move for this path.
static LangSlot ProbeWrapFree(LangModuleApi *api, void *, const LangSlot *args, int argc) {
  void *data = nullptr;
  if (argc < 1 || api->Vm(api)->RemoveWrap(api, args[0], ProbeWrapTagA(), &data) != LANG_OK) {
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
  const LangStatus st = api->Vm(api)->Wrap(api, obj, &opts);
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
  const LangStatus st = api->Coro(api)->Park(api, &opts, &resumed);
  return api->MakeInt(api, static_cast<int64_t>(st));
}

// parkBadFlags() -> Wrap-style flags validation on Park: LANG_INVALID_ARG.
static LangSlot ProbeParkBadFlags(LangModuleApi *api, void *, const LangSlot *, int) {
  LangParkOpts opts{};
  opts.structSize = sizeof(LangParkOpts);
  opts.flags = 1;
  int resumed = LANG_RESUMED;
  return api->MakeInt(api, static_cast<int64_t>(api->Coro(api)->Park(api, &opts, &resumed)));
}

// wakeNoContext() -> Wake without ioContext: LANG_INVALID_ARG.
static LangSlot ProbeWakeNoContext(LangModuleApi *api, void *, const LangSlot *, int) {
  LangWakeOpts opts{};
  opts.structSize = sizeof(LangWakeOpts);
  int delivered = LANG_WAKE_REJECTED;
  return api->MakeInt(api, static_cast<int64_t>(api->Coro(api)->Wake(api, &opts, &delivered)));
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
  const LangStatus st = api->Coro(api)->Wake(api, &opts, &delivered);
  return api->MakeInt(api, st == LANG_OK ? delivered : -static_cast<int64_t>(st));
}

static const LangFunctionReg kApiProbeModFunctions[] = {
  {"statusPlain", ProbeStatusPlain, nullptr, 0, nullptr},
  {"statusTyped", ProbeStatusTyped, nullptr, 0, nullptr},
  {"statusClean", ProbeStatusClean, nullptr, 0, nullptr},
  {"version", ProbeVersion, nullptr, 0, nullptr},
  {"structSizesMatch", ProbeStructSizesMatch, nullptr, 0, nullptr},
  {"retArgString", ProbeRetArgString, nullptr, 1, nullptr},
  {"retArgBytes", ProbeRetArgBytes, nullptr, 1, nullptr},
  {"retArgFunction", ProbeRetArgFunction, nullptr, 1, nullptr},
  {"makeUnconsumed", ProbeMakeUnconsumed, nullptr, 0, nullptr},
  {"objRoundtrip", ProbeObjRoundtrip, nullptr, 0, nullptr},
  {"listConsume", ProbeListConsume, nullptr, 1, nullptr},
  {"dictPutInto", ProbeDictPutInto, nullptr, 1, nullptr},
  {"setAddInto", ProbeSetAddInto, nullptr, 1, nullptr},
  {"listReadSum", ProbeListReadSum, nullptr, 1, nullptr},
  {"listGetAt", ProbeListGetAt, nullptr, 2, nullptr},
  {"listIterChild", ProbeListIterChild, nullptr, 1, nullptr},
  {"dictIterChild", ProbeDictIterChild, nullptr, 2, nullptr},
  {"dictGetAttr", ProbeDictGetAttr, nullptr, 2, nullptr},
  {"sumArgs", ProbeSumArgs, nullptr, -1, nullptr},
  {"weightedSumArgs", ProbeWeightedSumArgs, nullptr, -1, nullptr},
  {"raisePlain", ProbeRaisePlain, nullptr, 0, nullptr},
  {"raiseTyped", ProbeRaiseTyped, nullptr, 0, nullptr},
  {"raiseEx", ProbeRaiseEx, nullptr, 0, nullptr},
  {"callCb", ProbeCallCb, nullptr, 1, nullptr},
  {"cbIntoGcChurn", ProbeCbIntoGcChurn, nullptr, 1, nullptr},
  {"holdObject", ProbeHoldObject, nullptr, 0, nullptr},
  {"ensureModule", ProbeEnsureModule, nullptr, 1, nullptr},
  {"dictIterStop", ProbeDictIterStop, nullptr, 0, nullptr},
  {"listIterStop", ProbeListIterStop, nullptr, 0, nullptr},
  {"setIterStop", ProbeSetIterStop, nullptr, 0, nullptr},
  {"iterVisitsAll", ProbeIterVisitsAll, nullptr, 0, nullptr},
  {"callFnNegativeArgc", ProbeCallFnNegativeArgc, nullptr, 1, nullptr},
  {"registerProbeName", ProbeRegisterProbeName, nullptr, 0, nullptr},
  {"registerEmptyName", ProbeRegisterEmptyName, nullptr, 0, nullptr},
  {"registerDupName", ProbeRegisterDupName, nullptr, 0, nullptr},
  {"callModuleSameArray", ProbeCallModuleSameArray, nullptr, 0, nullptr},
  {"freeFunctionAfterSetAttr", ProbeFreeFunctionAfterSetAttr, nullptr, 1, nullptr},
  {"heldAttr", ProbeHeldAttr, nullptr, 0, nullptr},
  {"releaseHeld", ProbeReleaseHeld, nullptr, 0, nullptr},
  {"readFields", ProbeReadFields, nullptr, 1, nullptr},
  {"yieldProbe", ProbeYieldProbe, nullptr, 0, nullptr},
  {"callYielder", ProbeCallYielder, nullptr, 1, nullptr},
  {"makeIter", ProbeMakeIter, nullptr, 1, nullptr},
  {"iterDestroyed", ProbeIterDestroyed, nullptr, 0, nullptr},
  {"scopeBatch", ProbeScopeBatch, nullptr, 1, nullptr},
  {"scopeNested", ProbeScopeNested, nullptr, 0, nullptr},
  {"retainStringCrossCall", ProbeRetainStringCrossCall, nullptr, 1, nullptr},
  {"readRetainedString", ProbeReadRetainedString, nullptr, 0, nullptr},
  {"releaseRetainedString", ProbeReleaseRetainedString, nullptr, 0, nullptr},
  {"callSameStringTwice", ProbeCallSameStringTwice, nullptr, 2, nullptr},
  {"spawnWait", ProbeSpawnWait, nullptr, 2, nullptr},
  {"wrapNew", ProbeWrapNew, nullptr, 0, nullptr},
  {"wrapPeek", ProbeWrapPeek, nullptr, 1, nullptr},
  {"wrapBump", ProbeWrapBump, nullptr, 1, nullptr},
  {"wrapDoubleBind", ProbeWrapDoubleBind, nullptr, 1, nullptr},
  {"wrapBindSecondTag", ProbeWrapBindSecondTag, nullptr, 1, nullptr},
  {"wrapForeignTagPeek", ProbeWrapForeignTagPeek, nullptr, 1, nullptr},
  {"wrapBadFlags", ProbeWrapBadFlags, nullptr, 0, nullptr},
  {"wrapShortOpts", ProbeWrapShortOpts, nullptr, 0, nullptr},
  {"wrapFree", ProbeWrapFree, nullptr, 1, nullptr},
  {"wrapFinalizeCount", ProbeWrapFinalizeCount, nullptr, 0, nullptr},
  {"wrapOnPlainDict", ProbeWrapOnPlainDict, nullptr, 0, nullptr},
  {"parkNestedStatus", ProbeParkNestedStatus, nullptr, 0, nullptr},
  {"parkBadFlags", ProbeParkBadFlags, nullptr, 0, nullptr},
  {"wakeNoContext", ProbeWakeNoContext, nullptr, 0, nullptr},
  {"wakeFrameFree", ProbeWakeFrameFree, nullptr, 1, nullptr},
  {nullptr, nullptr, nullptr, 0, nullptr},
};

extern "C" AL_API int LangModuleInit(LangModuleApi *api) {
  if (api->version != LANG_MODULE_API_VERSION) {
    return 1;
  }

  api->RegisterFunctions(api, kApiProbeModFunctions);

  return 0;
}
