#include "array_adapter.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <string>
#include <utility>
#include <vector>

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
  if (api->NewFunction(api, func, data, argCount, argNames, &out) != LANG_OK) {
    return api->MakeVoid(api);
  }
  return out;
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

// ============================================================
// Internal ndarray data.
//
// A row-major float64 matrix/vector kept in C++ memory behind a
// LANG_SLOT_PTR attr ("__ctx") on a native object. All numeric work
// happens in C++; ALang lists are only touched at the boundary
// (ndarray(list) construction and .toList() conversion).
// ============================================================
struct NdArray {
  int ndim;                  // 1 or 2
  size_t rows;               // 2D: row count; 1D: vector length
  size_t cols;               // 2D: col count; 1D: 1
  std::vector<double> data;  // row-major
  // Op-granularity data access: native ops run on worker threads under
  // M:N scheduling, so a reader (sum) racing a writer (fill) on the same
  // array would tear. Writers take the exclusive side, readers share.
  mutable std::shared_mutex mu;
  // Snapshots whose buffers mirror this one's writes (set is the only
  // in-place mutation). The array's ".T" object holds `mirrorT` in the
  // transposed layout, and the ".T" of that object holds `mirrorC` in this
  // layout. Both objects stay reachable through the attribute chain rooted
  // at the array, so they outlive this payload. Set once at construction.
  NdArray *mirrorT{nullptr};
  NdArray *mirrorC{nullptr};
};

// Reader lock for one op's whole data access. Multi-array ops take shared
// locks only, so no lock ordering can deadlock. The mutating ops (fill/set)
// take MirrorLocks instead, which covers the mirrors of their writes.
static std::shared_lock<std::shared_mutex> LockRead(const NdArray *a) {
  return std::shared_lock<std::shared_mutex>(a->mu);
}

// Strict getters: a present-but-wrong-typed argument must
// raise TypeError, never be silently truncated to a default value.
// Returns false when the caller should throw TypeError; *out is untouched.
static bool TryGetNum(const LangSlot *args, int argc, int idx, double *out) {
  if (args[idx].type == LANG_SLOT_FLOAT) {
    *out = args[idx].value.floatVal;
    return true;
  }
  if (args[idx].type == LANG_SLOT_INT) {
    *out = static_cast<double>(args[idx].value.intVal);
    return true;
  }
  return false;
}

static bool TryGetInt(const LangSlot *args, int argc, int idx, int64_t *out) {
  // Floats are rejected: narrowing to int would silently truncate.
  if (args[idx].type == LANG_SLOT_INT) {
    *out = args[idx].value.intVal;
    return true;
  }
  return false;
}

// Lenient getters for call sites that pre-validate the slot type.
static double GetNum(const LangSlot *args, int argc, int idx, double def) {
  if (idx >= argc) {
    return def;
  }
  if (args[idx].type == LANG_SLOT_FLOAT) {
    return args[idx].value.floatVal;
  }
  if (args[idx].type == LANG_SLOT_INT) {
    return static_cast<double>(args[idx].value.intVal);
  }
  return def;
}

// The ndarray object's methods are registered with the NdArray bound as
// their data pointer (NewFunction), so the context arrives per call.
static NdArray *GetSelf(void *data) { return static_cast<NdArray *>(data); }

// Wrap tag for the NdArray payload of every array object this module
// creates. The address of this file-static is unique per loaded module
// instance, so an Unwrap with it can only ever match this module's own
// bindings. Lifetime note: the binding carries no finalize - the current
// per-object NdArray teardown is unchanged by this stage.
static uint64_t ArrayCtxTag() {
  static const char tagStorage = 0;
  return reinterpret_cast<uint64_t>(&tagStorage);
}

static NdArray *GetArrayArg(LangModuleApi *api, LangSlot slot) {
  if (slot.type != LANG_SLOT_OBJECT) {
    return nullptr;
  }
  void *ctxPtr = nullptr;
  if (api->Vm(api)->Unwrap(api, slot, ArrayCtxTag(), &ctxPtr) != LANG_OK) {
    return nullptr;
  }
  return static_cast<NdArray *>(ctxPtr);
}

// ============================================================
// Object construction
// ============================================================
static int CountListElem(LangModuleApi *api, LangSlot *elem, void *userCtx) {
  (void)api;
  (void)elem;
  (*(size_t *)userCtx)++;
  return 0;
}

static NdArray *Clone(const NdArray *src);

// Core constructor: installs the payload binding, the shape attributes and
// the method table. The ".T" attribute is attached by MakeNdArrayObject.
static LangSlot MakeNdArrayObjectBase(LangModuleApi *api, NdArray *arr) {
  LangSlot obj = api->NewContainer(api, LANG_CONTAINER_NONE);
  if (obj.type != LANG_SLOT_OBJECT) {
    delete arr;
    return api->MakeVoid(api);
  }

  {
    LangWrapOpts opts{};
    opts.structSize = sizeof(LangWrapOpts);
    opts.data = arr;
    opts.tag = ArrayCtxTag();
    api->Vm(api)->Wrap(api, obj, &opts);
  }

  LangSlot shapeSlot = api->NewContainer(api, LANG_CONTAINER_LIST);
  api->Set(api, shapeSlot, api->MakeVoid(api), api->MakeInt(api, static_cast<int64_t>(arr->rows)), LANG_SET_APPEND);
  if (arr->ndim == 2) {
    api->Set(api, shapeSlot, api->MakeVoid(api), api->MakeInt(api, static_cast<int64_t>(arr->cols)), LANG_SET_APPEND);
  }
  api->Set(api, ObjSlot(obj.value.objVal), api->MakeString(api, "shape", strlen("shape")), shapeSlot, LANG_SET_PUT);
  api->Set(api, ObjSlot(obj.value.objVal), api->MakeString(api, "ndim", strlen("ndim")), api->MakeInt(api, arr->ndim),
           LANG_SET_PUT);
  api->Set(api, ObjSlot(obj.value.objVal), api->MakeString(api, "size", strlen("size")),
           api->MakeInt(api, static_cast<int64_t>(arr->data.size())), LANG_SET_PUT);
  api->Set(api, ObjSlot(obj.value.objVal), api->MakeString(api, "dtype", strlen("dtype")), MkStr(api, "float64"),
           LANG_SET_PUT);

  api->Set(api, ObjSlot(obj.value.objVal), api->MakeString(api, "toList", strlen("toList")),
           NewFn(api, NdArrayToList, arr, 0, nullptr), LANG_SET_PUT);
  api->Set(api, ObjSlot(obj.value.objVal), api->MakeString(api, "matmul", strlen("matmul")),
           NewFn(api, NdArrayMatmul, arr, 1, nullptr), LANG_SET_PUT);
  api->Set(api, ObjSlot(obj.value.objVal), api->MakeString(api, "dot", strlen("dot")),
           NewFn(api, NdArrayDot, arr, 1, nullptr), LANG_SET_PUT);
  api->Set(api, ObjSlot(obj.value.objVal), api->MakeString(api, "transpose", strlen("transpose")),
           NewFn(api, NdArrayTranspose, arr, 0, nullptr), LANG_SET_PUT);
  api->Set(api, ObjSlot(obj.value.objVal), api->MakeString(api, "inverse", strlen("inverse")),
           NewFn(api, NdArrayInverse, arr, 0, nullptr), LANG_SET_PUT);
  api->Set(api, ObjSlot(obj.value.objVal), api->MakeString(api, "det", strlen("det")),
           NewFn(api, NdArrayDet, arr, 0, nullptr), LANG_SET_PUT);
  api->Set(api, ObjSlot(obj.value.objVal), api->MakeString(api, "add", strlen("add")),
           NewFn(api, NdArrayAdd, arr, 1, nullptr), LANG_SET_PUT);
  api->Set(api, ObjSlot(obj.value.objVal), api->MakeString(api, "sub", strlen("sub")),
           NewFn(api, NdArraySub, arr, 1, nullptr), LANG_SET_PUT);
  api->Set(api, ObjSlot(obj.value.objVal), api->MakeString(api, "mul", strlen("mul")),
           NewFn(api, NdArrayMul, arr, 1, nullptr), LANG_SET_PUT);
  api->Set(api, ObjSlot(obj.value.objVal), api->MakeString(api, "div", strlen("div")),
           NewFn(api, NdArrayDiv, arr, 1, nullptr), LANG_SET_PUT);
  api->Set(api, ObjSlot(obj.value.objVal), api->MakeString(api, "sum", strlen("sum")),
           NewFn(api, NdArraySum, arr, 0, nullptr), LANG_SET_PUT);
  api->Set(api, ObjSlot(obj.value.objVal), api->MakeString(api, "mean", strlen("mean")),
           NewFn(api, NdArrayMean, arr, 0, nullptr), LANG_SET_PUT);
  api->Set(api, ObjSlot(obj.value.objVal), api->MakeString(api, "max", strlen("max")),
           NewFn(api, NdArrayMax, arr, 0, nullptr), LANG_SET_PUT);
  api->Set(api, ObjSlot(obj.value.objVal), api->MakeString(api, "min", strlen("min")),
           NewFn(api, NdArrayMin, arr, 0, nullptr), LANG_SET_PUT);
  api->Set(api, ObjSlot(obj.value.objVal), api->MakeString(api, "abs", strlen("abs")),
           NewFn(api, NdArrayAbs, arr, 0, nullptr), LANG_SET_PUT);
  api->Set(api, ObjSlot(obj.value.objVal), api->MakeString(api, "sqrt", strlen("sqrt")),
           NewFn(api, NdArraySqrt, arr, 0, nullptr), LANG_SET_PUT);
  api->Set(api, ObjSlot(obj.value.objVal), api->MakeString(api, "reshape", strlen("reshape")),
           NewFn(api, NdArrayReshape, arr, -1, nullptr), LANG_SET_PUT);
  // New methods
  api->Set(api, ObjSlot(obj.value.objVal), api->MakeString(api, "norm", strlen("norm")),
           NewFn(api, NdArrayNorm, arr, -1, nullptr), LANG_SET_PUT);
  api->Set(api, ObjSlot(obj.value.objVal), api->MakeString(api, "trace", strlen("trace")),
           NewFn(api, NdArrayTrace, arr, 0, nullptr), LANG_SET_PUT);
  api->Set(api, ObjSlot(obj.value.objVal), api->MakeString(api, "fill", strlen("fill")),
           NewFn(api, NdArrayFill, arr, 1, nullptr), LANG_SET_PUT);
  api->Set(api, ObjSlot(obj.value.objVal), api->MakeString(api, "flatten", strlen("flatten")),
           NewFn(api, NdArrayFlatten, arr, 0, nullptr), LANG_SET_PUT);
  api->Set(api, ObjSlot(obj.value.objVal), api->MakeString(api, "copy", strlen("copy")),
           NewFn(api, NdArrayCopy, arr, 0, nullptr), LANG_SET_PUT);
  api->Set(api, ObjSlot(obj.value.objVal), api->MakeString(api, "at", strlen("at")),
           NewFn(api, NdArrayAt, arr, -1, nullptr), LANG_SET_PUT);
  api->Set(api, ObjSlot(obj.value.objVal), api->MakeString(api, "set", strlen("set")),
           NewFn(api, NdArraySet, arr, -1, nullptr), LANG_SET_PUT);
  api->Set(api, ObjSlot(obj.value.objVal), api->MakeString(api, "row", strlen("row")),
           NewFn(api, NdArrayRow, arr, 1, nullptr), LANG_SET_PUT);
  api->Set(api, ObjSlot(obj.value.objVal), api->MakeString(api, "col", strlen("col")),
           NewFn(api, NdArrayCol, arr, 1, nullptr), LANG_SET_PUT);
  api->Set(api, ObjSlot(obj.value.objVal), api->MakeString(api, "apply", strlen("apply")),
           NewFn(api, NdArrayApply, arr, 1, nullptr), LANG_SET_PUT);
  api->Set(api, ObjSlot(obj.value.objVal), api->MakeString(api, "__finalize", strlen("__finalize")),
           NewFn(api, NdArrayFinalize, arr, 0, nullptr), LANG_SET_PUT);

  return obj;
}

// A new NdArray holding the transposed copy of `arr` (a plain copy in 1D).
static NdArray *TransposeData(const NdArray *arr) {
  NdArray *t = new NdArray();
  if (arr->ndim == 2) {
    t->ndim = 2;
    t->rows = arr->cols;
    t->cols = arr->rows;
    t->data.assign(arr->rows * arr->cols, 0.0);
    for (size_t i = 0; i < arr->rows; i++) {
      for (size_t j = 0; j < arr->cols; j++) {
        t->data[j * arr->rows + i] = arr->data[i * arr->cols + j];
      }
    }
  } else {
    // 1D transpose is itself
    t->ndim = 1;
    t->rows = arr->rows;
    t->cols = 1;
    t->data = arr->data;
  }
  return t;
}

// ".T" of every array is an independent snapshot of the array's data taken
// when the array is built, the same contract as row()/col() extraction: a
// transposed copy whose own ".T" is in turn an independent copy of the
// original layout. The chain alternates between those two snapshots and
// never reaches back to the live array, so nothing obtained through ".T"
// aliases the array it was taken from.
static LangSlot MakeNdArrayObject(LangModuleApi *api, NdArray *arr) {
  LangSlot obj = MakeNdArrayObjectBase(api, arr);
  if (obj.type != LANG_SLOT_OBJECT) {
    return obj;
  }
  NdArray *t = TransposeData(arr);
  NdArray *c = Clone(arr);
  LangSlot tObj = MakeNdArrayObjectBase(api, t);
  LangSlot cObj = MakeNdArrayObjectBase(api, c);
  LangSlot nameT = api->MakeString(api, "T", strlen("T"));
  if (tObj.type == LANG_SLOT_OBJECT && cObj.type == LANG_SLOT_OBJECT) {
    // Writes through set are mirrored, so a.T always equals the transpose
    // of a's current data and a.T.T always equals a's data.
    arr->mirrorT = t;
    arr->mirrorC = c;
    t->mirrorT = c;
    c->mirrorT = t;
    api->Set(api, tObj, nameT, cObj, LANG_SET_PUT);
    api->Set(api, cObj, nameT, tObj, LANG_SET_PUT);
    api->Set(api, obj, nameT, tObj, LANG_SET_PUT);
  }
  return obj;
}

// ============================================================
// ndarray(list) — construct from a (possibly nested) ALang list
// ============================================================
struct ScanOuterCtx {
  int mode = 0;  // 0 empty, 1 1d, 2 2d, -1 mixed/error
  size_t rows = 0;
  size_t cols = 0;
  bool first = true;
  bool rectError = false;
  bool elemError = false;
};

struct ScanInnerCtx {
  bool bad = false;
};

static int ScanInnerElem(LangModuleApi *api, LangSlot *elem, void *userCtx) {
  (void)api;
  auto *ctx = static_cast<ScanInnerCtx *>(userCtx);
  if (elem->type != LANG_SLOT_INT && elem->type != LANG_SLOT_FLOAT) {
    ctx->bad = true;
    return 1;
  }
  return 0;
}

static int ScanOuterElem(LangModuleApi *api, LangSlot *elem, void *userCtx) {
  auto *ctx = static_cast<ScanOuterCtx *>(userCtx);
  if (elem->type == LANG_SLOT_OBJECT) {
    if (ctx->mode == 1) {
      ctx->mode = -1;  // mixed 1d/2d
      return 1;
    }
    ctx->mode = 2;
    size_t len = 0;
    LangSlot iterSlot1 = api->Iter(api, *elem, LANG_READ_HAND_OUT);
    LangSlot iterKey1{};
    iterKey1.type = LANG_SLOT_VOID;
    LangSlot iterVal1{};
    iterVal1.type = LANG_SLOT_VOID;
    while (api->Next(api, iterSlot1, &iterKey1, &iterVal1)) {
      if (CountListElem(api, &iterVal1, &len) != 0) {
        break;
      }
    };
    if (ctx->first) {
      ctx->first = false;
      ctx->cols = len;
    } else if (len != ctx->cols) {
      ctx->rectError = true;
      return 1;
    }
    ScanInnerCtx inner;
    LangSlot iterSlot2 = api->Iter(api, *elem, LANG_READ_HAND_OUT);
    LangSlot iterKey2{};
    iterKey2.type = LANG_SLOT_VOID;
    LangSlot iterVal2{};
    iterVal2.type = LANG_SLOT_VOID;
    while (api->Next(api, iterSlot2, &iterKey2, &iterVal2)) {
      if (ScanInnerElem(api, &iterVal2, &inner) != 0) {
        break;
      }
    };
    if (inner.bad) {
      ctx->elemError = true;
      return 1;
    }
    ctx->rows++;
  } else if (elem->type == LANG_SLOT_INT || elem->type == LANG_SLOT_FLOAT) {
    if (ctx->mode == 2) {
      ctx->mode = -1;
      return 1;
    }
    ctx->mode = 1;
    ctx->rows++;
  } else {
    ctx->mode = -1;
    return 1;
  }
  return 0;
}

struct FillRowCtx {
  NdArray *out;
  size_t base;
  size_t pos;
};

static int FillNumber(LangModuleApi *api, LangSlot *elem, void *userCtx) {
  (void)api;
  auto *ctx = static_cast<FillRowCtx *>(userCtx);
  if (elem->type == LANG_SLOT_INT) {
    ctx->out->data[ctx->base + ctx->pos] = static_cast<double>(elem->value.intVal);
  } else if (elem->type == LANG_SLOT_FLOAT) {
    ctx->out->data[ctx->base + ctx->pos] = elem->value.floatVal;
  } else {
    return 1;
  }
  ctx->pos++;
  return 0;
}

struct Fill2DCtx {
  NdArray *out;
  size_t cols;
  size_t row;
};

static int Fill2DOuter(LangModuleApi *api, LangSlot *elem, void *userCtx) {
  auto *ctx = static_cast<Fill2DCtx *>(userCtx);
  FillRowCtx rc;
  rc.out = ctx->out;
  rc.base = ctx->row * ctx->cols;
  rc.pos = 0;
  LangSlot iterSlot3 = api->Iter(api, *elem, LANG_READ_HAND_OUT);
  LangSlot iterKey3{};
  iterKey3.type = LANG_SLOT_VOID;
  LangSlot iterVal3{};
  iterVal3.type = LANG_SLOT_VOID;
  while (api->Next(api, iterSlot3, &iterKey3, &iterVal3)) {
    if (FillNumber(api, &iterVal3, &rc) != 0) {
      break;
    }
  };
  ctx->row++;
  return 0;
}

// Returns a heap NdArray (caller owns) or nullptr (err set).
static NdArray *FromList(LangModuleApi *api, const LangSlot *listSlot, std::string &err) {
  if (listSlot == nullptr || listSlot->type != LANG_SLOT_OBJECT) {
    err = "array.ndarray expects a list";
    return nullptr;
  }
  ScanOuterCtx scan;
  LangSlot iterSlot4 = api->Iter(api, *listSlot, LANG_READ_HAND_OUT);
  LangSlot iterKey4{};
  iterKey4.type = LANG_SLOT_VOID;
  LangSlot iterVal4{};
  iterVal4.type = LANG_SLOT_VOID;
  while (api->Next(api, iterSlot4, &iterKey4, &iterVal4)) {
    if (ScanOuterElem(api, &iterVal4, &scan) != 0) {
      break;
    }
  };
  if (scan.mode == -1) {
    err = "array.ndarray: mixed 1D/2D input";
    return nullptr;
  }
  if (scan.rectError) {
    err = "array.ndarray: non-rectangular matrix";
    return nullptr;
  }
  if (scan.elemError) {
    err = "array.ndarray: elements must be numbers";
    return nullptr;
  }
  if (scan.rows == 0 || (scan.mode == 2 && scan.cols == 0)) {
    // empty input is rejected rather than producing an
    // array with shape [0] or [n, 0].
    err = "array.ndarray: empty list";
    return nullptr;
  }

  NdArray *out = new NdArray();
  if (scan.mode == 2) {
    out->ndim = 2;
    out->rows = scan.rows;
    out->cols = scan.cols;
    out->data.assign(scan.rows * scan.cols, 0.0);
    Fill2DCtx fc;
    fc.out = out;
    fc.cols = scan.cols;
    fc.row = 0;
    LangSlot iterSlot5 = api->Iter(api, *listSlot, LANG_READ_HAND_OUT);
    LangSlot iterKey5{};
    iterKey5.type = LANG_SLOT_VOID;
    LangSlot iterVal5{};
    iterVal5.type = LANG_SLOT_VOID;
    while (api->Next(api, iterSlot5, &iterKey5, &iterVal5)) {
      if (Fill2DOuter(api, &iterVal5, &fc) != 0) {
        break;
      }
    };
  } else {
    out->ndim = 1;
    out->rows = scan.rows;
    out->cols = 1;
    out->data.resize(scan.rows);
    FillRowCtx rc;
    rc.out = out;
    rc.base = 0;
    rc.pos = 0;
    LangSlot iterSlot6 = api->Iter(api, *listSlot, LANG_READ_HAND_OUT);
    LangSlot iterKey6{};
    iterKey6.type = LANG_SLOT_VOID;
    LangSlot iterVal6{};
    iterVal6.type = LANG_SLOT_VOID;
    while (api->Next(api, iterSlot6, &iterKey6, &iterVal6)) {
      if (FillNumber(api, &iterVal6, &rc) != 0) {
        break;
      }
    };
  }
  return out;
}

// Report a typed error (ValueError/ArithmeticError/TypeError/...) and return
// a void slot for the caller to return; the boundary raises the error.
// msg should already carry context (e.g. "matmul: ...").
static LangSlot Fail(LangModuleApi *api, const char *className, const std::string &msg) {
  RaiseErr(api, className, msg.c_str());
  return api->MakeVoid(api);
}

// Convenience wrappers by error class
static LangSlot FailValue(LangModuleApi *api, const std::string &msg) { return Fail(api, "ValueError", msg); }
static LangSlot FailArith(LangModuleApi *api, const std::string &msg) { return Fail(api, "ArithmeticError", msg); }
static LangSlot FailType(LangModuleApi *api, const std::string &msg) { return Fail(api, "TypeError", msg); }

// Element-count ceiling for a single constructor allocation (1e9 doubles =
// 8 GB): larger shapes are spelling mistakes or integer overflow, not intent.
static const int64_t kArrayMaxElements = 1000000000LL;

// Positive-dimension product check for the constructors: rejects shapes
// above the ceiling WITHOUT multiplying (a > MAX / b) - the wrapped product
// of eye(2^32) is zero and signed overflow is UB, so the product itself can
// never be tested.
static bool DimProductOutOfRange(int64_t a, int64_t b) {
  return a > kArrayMaxElements || b > kArrayMaxElements || a > kArrayMaxElements / b;
}

// ============================================================
// Module-level constructors
// ============================================================
LangSlot ArrayNdarray(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc != 1 || args[0].type != LANG_SLOT_OBJECT) {
    return FailType(api, "array.ndarray expects a list argument");
  }
  // Dicts and sets iterated zero elements through the list iterator and
  // surfaced as "empty list" ValueErrors; require a real list (SPEC: the
  // argument type itself is a TypeError).
  if (api->ContainerKind(api, args[0].value.objVal) != LANG_CONTAINER_LIST) {
    return FailType(api, "array.ndarray expects a list argument");
  }
  std::string err;
  NdArray *arr = FromList(api, &args[0], err);
  if (arr == nullptr) {
    return FailValue(api, err);
  }
  return MakeNdArrayObject(api, arr);
}

static LangSlot MakeFilled(LangModuleApi *api, int ndim, int64_t r, int64_t c, double value, int one) {
  if (r <= 0 || (ndim == 2 && (c <= 0))) {
    return FailValue(api, "array: invalid dimensions");
  }
  if (ndim == 2 && DimProductOutOfRange(r, c)) {
    return FailValue(api, "array: dimensions exceed the element ceiling");
  }
  NdArray *out = new NdArray();
  out->ndim = ndim;
  if (ndim == 2) {
    out->rows = (size_t)r;
    out->cols = (size_t)c;
    out->data.assign((size_t)(r * c), one ? 1.0 : value);
  } else {
    out->rows = (size_t)r;
    out->cols = 1;
    out->data.assign((size_t)r, one ? 1.0 : value);
  }
  return MakeNdArrayObject(api, out);
}

LangSlot ArrayZeros(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc < 1) {
    return FailType(api, "array.zeros expects r [, c]");
  }
  int64_t r, c;
  if (!TryGetInt(args, argc, 0, &r)) {
    return FailType(api, "array.zeros: dimensions must be ints");
  }
  bool hasC = argc >= 2;
  if (hasC && !TryGetInt(args, argc, 1, &c)) {
    return FailType(api, "array.zeros: dimensions must be ints");
  }
  return MakeFilled(api, hasC ? 2 : 1, r, hasC ? c : -1, 0.0, 0);
}

LangSlot ArrayOnes(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc < 1) {
    return FailType(api, "array.ones expects r [, c]");
  }
  int64_t r, c;
  if (!TryGetInt(args, argc, 0, &r)) {
    return FailType(api, "array.ones: dimensions must be ints");
  }
  bool hasC = argc >= 2;
  if (hasC && !TryGetInt(args, argc, 1, &c)) {
    return FailType(api, "array.ones: dimensions must be ints");
  }
  return MakeFilled(api, hasC ? 2 : 1, r, hasC ? c : -1, 1.0, 1);
}

LangSlot ArrayEye(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc < 1) {
    return FailType(api, "array.eye expects n");
  }
  int64_t n;
  if (!TryGetInt(args, argc, 0, &n)) {
    return FailType(api, "array.eye: n must be an int");
  }
  if (n <= 0) {
    return FailValue(api, "array.eye expects n > 0");
  }
  if (DimProductOutOfRange(n, n)) {
    return FailValue(api, "array.eye: dimensions exceed the element ceiling");
  }
  NdArray *out = new NdArray();
  out->ndim = 2;
  out->rows = (size_t)n;
  out->cols = (size_t)n;
  out->data.assign((size_t)(n * n), 0.0);
  for (size_t i = 0; i < (size_t)n; i++) {
    out->data[i * (size_t)n + i] = 1.0;
  }
  return MakeNdArrayObject(api, out);
}

LangSlot ArrayArange(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  double start = 0.0, step = 1.0;
  double stop = 0.0;
  if (argc == 0) {
    return FailValue(api, "array.arange expects stop | start, stop [, step]");
  }
  if (argc >= 1 && !TryGetNum(args, argc, 0, &stop)) {
    return FailType(api, "array.arange: arguments must be numbers");
  }
  if (argc >= 2) {
    if (!TryGetNum(args, argc, 0, &start) || !TryGetNum(args, argc, 1, &stop)) {
      return FailType(api, "array.arange: arguments must be numbers");
    }
  }
  if (argc >= 3) {
    if (!TryGetNum(args, argc, 2, &step)) {
      return FailType(api, "array.arange: arguments must be numbers");
    }
  }
  if (step == 0.0) {
    return FailValue(api, "array.arange step cannot be 0");
  }
  // Half-open interval [start, stop): count = ceil((stop-start)/step), with a
  // post-check to guard floating-point drift (fixes arange(10,0,-3) dropping
  // the trailing element that satisfies start + i*step > stop).
  // The raw ratio is validated BEFORE the size_t conversion: a NaN, infinity,
  // or beyond-ceiling ratio converted to size_t is UB (saturates to SIZE_MAX
  // on arm64, produces a platform sentinel elsewhere) - the conversion must
  // only see a finite in-range value.
  size_t count = 0;
  if (step > 0 && stop > start) {
    double raw = (stop - start) / step;
    if (std::isnan(raw) || std::isinf(raw) || raw > (double)kArrayMaxElements) {
      return FailValue(api, "array.arange: element count exceeds the ceiling");
    }
    count = static_cast<size_t>(ceil(raw));
    if (count > 0 && start + static_cast<double>(count - 1) * step >= stop) {
      count--;
    }
  } else if (step < 0 && stop < start) {
    double raw = (start - stop) / (-step);
    if (std::isnan(raw) || std::isinf(raw) || raw > (double)kArrayMaxElements) {
      return FailValue(api, "array.arange: element count exceeds the ceiling");
    }
    count = static_cast<size_t>(ceil(raw));
    if (count > 0 && start + static_cast<double>(count - 1) * step <= stop) {
      count--;
    }
  }
  // The element count is a heap allocation like any other: honor the runtime
  // heap quota before reserving.
  if (api->GetQuota != nullptr) {
    int64_t heapQuota = api->GetQuota(api, "heap");
    if (heapQuota > 0 && static_cast<int64_t>(count) * 8 > heapQuota) {
      return FailValue(api, "array.arange: element count exceeds the heap quota");
    }
  }
  NdArray *out = new NdArray();
  out->ndim = 1;
  out->rows = count;
  out->cols = 1;
  out->data.reserve(count);
  for (size_t i = 0; i < count; i++) {
    out->data.push_back(start + i * step);
  }
  return MakeNdArrayObject(api, out);
}

static NdArray *Clone(const NdArray *src) {
  NdArray *out = new NdArray();
  out->ndim = src->ndim;
  out->rows = src->rows;
  out->cols = src->cols;
  out->data = src->data;
  return out;
}

LangSlot ArrayZerosLike(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  NdArray *a = argc >= 1 ? GetArrayArg(api, args[0]) : nullptr;
  if (a == nullptr) {
    return FailType(api, "array.zerosLike expects an ndarray");
  }
  NdArray *out = Clone(a);
  for (auto &v : out->data) {
    v = 0.0;
  }
  return MakeNdArrayObject(api, out);
}

LangSlot ArrayOnesLike(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  NdArray *a = argc >= 1 ? GetArrayArg(api, args[0]) : nullptr;
  if (a == nullptr) {
    return FailType(api, "array.onesLike expects an ndarray");
  }
  NdArray *out = Clone(a);
  for (auto &v : out->data) {
    v = 1.0;
  }
  return MakeNdArrayObject(api, out);
}

// linspace(start, stop[, num=50]) — num evenly spaced samples incl. endpoints
LangSlot ArrayLinspace(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc < 2 || (args[0].type != LANG_SLOT_INT && args[0].type != LANG_SLOT_FLOAT) ||
      (args[1].type != LANG_SLOT_INT && args[1].type != LANG_SLOT_FLOAT)) {
    return FailType(api, "linspace requires (start: num, stop: num[, num: int])");
  }
  double start = args[0].type == LANG_SLOT_INT ? static_cast<double>(args[0].value.intVal) : args[0].value.floatVal;
  double stop = args[1].type == LANG_SLOT_INT ? static_cast<double>(args[1].value.intVal) : args[1].value.floatVal;
  int64_t num = 50;
  if (argc >= 3) {
    if (args[2].type != LANG_SLOT_INT) {
      return FailType(api, "linspace: count must be a positive int");
    }
    if (args[2].value.intVal <= 0) {
      return FailValue(api, "linspace: count must be a positive int");
    }
    num = args[2].value.intVal;
  }
  NdArray *out = new NdArray();
  out->ndim = 1;
  out->rows = (size_t)num;
  out->cols = 1;
  out->data.resize((size_t)num);
  if (num == 1) {
    out->data[0] = start;
  } else {
    double stepSize = (stop - start) / static_cast<double>(num - 1);
    for (int64_t i = 0; i < num; i++) {
      out->data[(size_t)i] = start + stepSize * static_cast<double>(i);
    }
    out->data[(size_t)(num - 1)] = stop;  // exact endpoint
  }
  return MakeNdArrayObject(api, out);
}

// diag(v) — n x n matrix with v on the diagonal (v: list or 1D ndarray)
struct DiagFillCtx {
  std::vector<double> *vals;
  size_t i;
};

static int DiagFillElem(LangModuleApi *api, LangSlot *elem, void *userCtx) {
  (void)api;
  auto *c = static_cast<DiagFillCtx *>(userCtx);
  (*c->vals)[c->i++] = elem->type == LANG_SLOT_INT ? static_cast<double>(elem->value.intVal) : elem->value.floatVal;
  return 0;
}

LangSlot ArrayDiag(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  std::vector<double> vals;
  if (argc < 1 || args[0].type != LANG_SLOT_OBJECT) {
    return FailType(api, "diag expects a 1D numeric list or ndarray");
  }
  // Prefer the ndarray fast path; otherwise treat as plain numeric list.
  bool filled = false;
  NdArray *a = GetArrayArg(api, args[0]);
  if (a != nullptr) {
    if (a->ndim != 1) {
      return FailValue(api, "diag expects a 1D numeric list or ndarray");
    }
    vals = a->data;
    filled = true;
  }
  if (!filled) {
    bool allNum = true;
    LangSlot iterSlot7 = api->Iter(api, args[0], LANG_READ_HAND_OUT);
    LangSlot iterKey7{};
    iterKey7.type = LANG_SLOT_VOID;
    LangSlot iterVal7{};
    iterVal7.type = LANG_SLOT_VOID;
    while (api->Next(api, iterSlot7, &iterKey7, &iterVal7)) {
      if ([](LangModuleApi *api2, LangSlot *elem, void *userCtx) {
            (void)api2;
            auto *ok = static_cast<bool *>(userCtx);
            if (elem->type != LANG_SLOT_INT && elem->type != LANG_SLOT_FLOAT) {
              *ok = false;
              return 1;
            }
            return 0;
          }(api, &iterVal7, &allNum) != 0) {
        break;
      }
    };
    if (!allNum) {
      return FailValue(api, "diag expects a 1D numeric list or ndarray");
    }
    size_t n = 0;
    LangSlot iterSlot8 = api->Iter(api, args[0], LANG_READ_HAND_OUT);
    LangSlot iterKey8{};
    iterKey8.type = LANG_SLOT_VOID;
    LangSlot iterVal8{};
    iterVal8.type = LANG_SLOT_VOID;
    while (api->Next(api, iterSlot8, &iterKey8, &iterVal8)) {
      if (CountListElem(api, &iterVal8, &n) != 0) {
        break;
      }
    };
    vals.resize(n);
    DiagFillCtx ctx{&vals, 0};
    LangSlot iterSlot9 = api->Iter(api, args[0], LANG_READ_HAND_OUT);
    LangSlot iterKey9{};
    iterKey9.type = LANG_SLOT_VOID;
    LangSlot iterVal9{};
    iterVal9.type = LANG_SLOT_VOID;
    while (api->Next(api, iterSlot9, &iterKey9, &iterVal9)) {
      if (DiagFillElem(api, &iterVal9, &ctx) != 0) {
        break;
      }
    };
  }
  size_t n = vals.size();
  NdArray *out = new NdArray();
  out->ndim = 2;
  out->rows = n;
  out->cols = n;
  out->data.assign(n * n, 0.0);
  for (size_t i = 0; i < n; i++) {
    out->data[i * n + i] = vals[i];
  }
  return MakeNdArrayObject(api, out);
}

// full(shape, val) — shape: int (1D length) or [r, c] / [n] list
LangSlot ArrayFull(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc < 2 || (args[1].type != LANG_SLOT_INT && args[1].type != LANG_SLOT_FLOAT)) {
    return FailType(api, "full requires (shape, value)");
  }
  double val = args[1].type == LANG_SLOT_INT ? static_cast<double>(args[1].value.intVal) : args[1].value.floatVal;
  NdArray *out = new NdArray();
  if (args[0].type == LANG_SLOT_INT) {
    if (args[0].value.intVal <= 0 || args[0].value.intVal > kArrayMaxElements) {
      delete out;
      return FailValue(api, "full: invalid dimensions");
    }
    out->ndim = 1;
    out->rows = (size_t)args[0].value.intVal;
    out->cols = 1;
    out->data.assign(out->rows, val);
    return MakeNdArrayObject(api, out);
  }
  if (args[0].type != LANG_SLOT_OBJECT) {
    delete out;
    return FailType(api, "full: shape must be int or list");
  }
  if (api->ContainerKind(api, args[0].value.objVal) != LANG_CONTAINER_LIST) {
    // Dicts and sets iterated zero elements and silently degraded to 1D.
    delete out;
    return FailType(api, "full: shape must be int or list");
  }
  // Read dims from list; a non-int element is a TypeError (a silent drop
  // turned full([2.5, 3], v) into a length-3 1D array).
  struct ShapeCtx {
    std::vector<int64_t> dims;
    bool bad;
  } sc{{}, false};
  LangSlot iterSlot10 = api->Iter(api, args[0], LANG_READ_HAND_OUT);
  LangSlot iterKey10{};
  iterKey10.type = LANG_SLOT_VOID;
  LangSlot iterVal10{};
  iterVal10.type = LANG_SLOT_VOID;
  while (api->Next(api, iterSlot10, &iterKey10, &iterVal10)) {
    if ([](LangModuleApi *api2, LangSlot *elem, void *userCtx) {
          (void)api2;
          auto *c = static_cast<ShapeCtx *>(userCtx);
          if (elem->type == LANG_SLOT_INT) {
            c->dims.push_back(elem->value.intVal);
          } else {
            c->bad = true;
          }
          return 0;
        }(api, &iterVal10, &sc) != 0) {
      break;
    }
  };
  if (sc.bad) {
    delete out;
    return FailType(api, "full: shape elements must be ints");
  }
  std::vector<int64_t> &dims = sc.dims;
  if (dims.size() == 1 && dims[0] > 0) {
    if (dims[0] > kArrayMaxElements) {
      delete out;
      return FailValue(api, "full: dimensions exceed the element ceiling");
    }
    out->ndim = 1;
    out->rows = (size_t)dims[0];
    out->cols = 1;
    out->data.assign(out->rows, val);
    return MakeNdArrayObject(api, out);
  }
  if (dims.size() == 2 && dims[0] > 0 && dims[1] > 0) {
    if (DimProductOutOfRange(dims[0], dims[1])) {
      delete out;
      return FailValue(api, "full: dimensions exceed the element ceiling");
    }
    out->ndim = 2;
    out->rows = (size_t)dims[0];
    out->cols = (size_t)dims[1];
    out->data.assign((size_t)(dims[0] * dims[1]), val);
    return MakeNdArrayObject(api, out);
  }
  delete out;
  return FailValue(api, "full: invalid dimensions");
}

// identity(n) — alias of eye(n)
LangSlot ArrayIdentity(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  return ArrayEye(api, data, args, argc);
}

// fromBytes(data[, dtype="float64"]) — little-endian float64 interpretation
LangSlot ArrayFromBytes(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_BYTES) {
    return FailType(api, "fromBytes requires bytes data");
  }
  const auto *buf = static_cast<const LangBytesBuffer *>(args[0].value.ptrVal);
  if (argc >= 2 && args[1].type == LANG_SLOT_STRING) {
    std::string dtype = args[1].value.strVal;
    if (dtype != "float64") {
      return FailValue(api, "fromBytes: only \"float64\" dtype is supported");
    }
  }
  if (buf->len % sizeof(double) != 0) {
    return FailValue(api, "fromBytes: byte length must be a multiple of 8");
  }
  size_t n = buf->len / sizeof(double);
  NdArray *out = new NdArray();
  out->ndim = 1;
  out->rows = n;
  out->cols = 1;
  out->data.resize(n);
  memcpy(out->data.data(), buf->data, buf->len);  // host is little-endian
  return MakeNdArrayObject(api, out);
}

// ============================================================
// Object methods
// ============================================================
static LangSlot MakeRowList(LangModuleApi *api, const NdArray *arr, size_t row) {
  LangSlot list = api->NewContainer(api, LANG_CONTAINER_LIST);
  size_t base = row * arr->cols;
  for (size_t j = 0; j < arr->cols; j++) {
    api->Set(api, list, api->MakeVoid(api), api->MakeFloat(api, arr->data[base + j]), LANG_SET_APPEND);
  }
  return list;
}

LangSlot NdArrayToList(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  NdArray *self = GetSelf(data);
  // Reader op: shared for the whole data access.
  std::shared_lock<std::shared_mutex> rlock = LockRead(self);
  if (self == nullptr) {
    return FailType(api, "toList called on invalid ndarray");
  }
  LangSlot list = api->NewContainer(api, LANG_CONTAINER_LIST);
  if (self->ndim == 2) {
    for (size_t i = 0; i < self->rows; i++) {
      LangSlot row = MakeRowList(api, self, i);
      api->Set(api, list, api->MakeVoid(api), row, LANG_SET_APPEND);
    }
  } else {
    for (size_t i = 0; i < self->rows; i++) {
      api->Set(api, list, api->MakeVoid(api), api->MakeFloat(api, self->data[i]), LANG_SET_APPEND);
    }
  }
  return list;
}

// 1D(1,)@1D(n,) -> scalar
// 2D(m,n)@2D(n,p) -> (m,p)
// 2D(m,n)@1D(n,) -> (m,)
// 1D(n,)@2D(n,p) -> (p,)
static LangSlot DoMatmul(LangModuleApi *api, const NdArray *a, const NdArray *b, bool isDot) {
  if (a->ndim == 1 && b->ndim == 1) {
    if (a->rows != b->rows) {
      return FailValue(api, "matmul: 1D shapes mismatch");
    }
    double acc = 0.0;
    for (size_t i = 0; i < a->rows; i++) {
      acc += a->data[i] * b->data[i];
    }
    return api->MakeFloat(api, acc);
  }
  if (a->ndim == 2 && b->ndim == 2) {
    if (a->cols != b->rows) {
      return FailValue(api, "matmul: inner dimensions mismatch");
    }
    size_t m = a->rows, n = a->cols, p = b->cols;
    NdArray *out = new NdArray();
    out->ndim = 2;
    out->rows = m;
    out->cols = p;
    out->data.assign(m * p, 0.0);
    for (size_t i = 0; i < m; i++) {
      for (size_t k = 0; k < n; k++) {
        double av = a->data[i * n + k];
        // No zero skip: 0 * NaN/inf is NaN per IEEE and numpy semantics, and
        // skipping the zero factor silently produced 0 for those rows.
        for (size_t j = 0; j < p; j++) {
          out->data[i * p + j] += av * b->data[k * p + j];
        }
      }
    }
    return MakeNdArrayObject(api, out);
  }
  if (a->ndim == 2 && b->ndim == 1) {
    if (a->cols != b->rows) {
      return FailValue(api, "matmul: inner dimensions mismatch");
    }
    size_t m = a->rows, n = a->cols;
    NdArray *out = new NdArray();
    out->ndim = 1;
    out->rows = m;
    out->cols = 1;
    out->data.assign(m, 0.0);
    for (size_t i = 0; i < m; i++) {
      double acc = 0.0;
      for (size_t k = 0; k < n; k++) {
        acc += a->data[i * n + k] * b->data[k];
      }
      out->data[i] = acc;
    }
    return MakeNdArrayObject(api, out);
  }
  if (a->ndim == 1 && b->ndim == 2) {
    if (a->rows != b->rows) {
      return FailValue(api, "matmul: inner dimensions mismatch");
    }
    size_t n = a->rows, p = b->cols;
    NdArray *out = new NdArray();
    out->ndim = 1;
    out->rows = p;
    out->cols = 1;
    out->data.assign(p, 0.0);
    for (size_t j = 0; j < p; j++) {
      double acc = 0.0;
      for (size_t k = 0; k < n; k++) {
        acc += a->data[k] * b->data[k * p + j];
      }
      out->data[j] = acc;
    }
    return MakeNdArrayObject(api, out);
  }
  (void)isDot;
  return FailValue(api, "matmul: unsupported shapes");
}

LangSlot NdArrayMatmul(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  NdArray *self = GetSelf(data);
  // Reader op: shared for the whole data access.
  std::shared_lock<std::shared_mutex> rlock = LockRead(self);
  NdArray *other = argc >= 1 ? GetArrayArg(api, args[0]) : nullptr;
  if (self == nullptr || other == nullptr) {
    return FailType(api, "matmul expects an ndarray argument");
  }
  return DoMatmul(api, self, other, false);
}

LangSlot NdArrayDot(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  NdArray *self = GetSelf(data);
  // Reader op: shared for the whole data access.
  std::shared_lock<std::shared_mutex> rlock = LockRead(self);
  NdArray *other = argc >= 1 ? GetArrayArg(api, args[0]) : nullptr;
  if (self == nullptr || other == nullptr) {
    return FailType(api, "dot expects an ndarray argument");
  }
  return DoMatmul(api, self, other, true);
}

LangSlot NdArrayTranspose(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  NdArray *self = GetSelf(data);
  // Reader op: shared for the whole data access.
  std::shared_lock<std::shared_mutex> rlock = LockRead(self);
  if (self == nullptr) {
    return FailType(api, "transpose called on invalid ndarray");
  }
  if (self->ndim == 1) {
    return MakeNdArrayObject(api, Clone(self));
  }
  NdArray *out = new NdArray();
  out->ndim = 2;
  out->rows = self->cols;
  out->cols = self->rows;
  out->data.assign(self->cols * self->rows, 0.0);
  for (size_t i = 0; i < self->rows; i++) {
    for (size_t j = 0; j < self->cols; j++) {
      out->data[j * self->rows + i] = self->data[i * self->cols + j];
    }
  }
  return MakeNdArrayObject(api, out);
}

LangSlot NdArrayReshape(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  NdArray *self = GetSelf(data);
  // Reader op: shared for the whole data access.
  std::shared_lock<std::shared_mutex> rlock = LockRead(self);
  if (self == nullptr) {
    return FailType(api, "reshape called on invalid ndarray");
  }
  int64_t r = -1, c = -1;
  if (argc != 2) {
    // SPEC's reshape takes both dimensions; a single-arg form silently
    // inferred the column count.
    return FailType(api, "reshape requires exactly two dimensions (r, c)");
  }
  if (!TryGetInt(args, argc, 0, &r)) {
    return FailType(api, "reshape: dimensions must be ints");
  }
  if (!TryGetInt(args, argc, 1, &c)) {
    return FailType(api, "reshape: dimensions must be ints");
  }
  size_t total = self->data.size();
  if (r == -1 && c == -1) {
    return FailValue(api, "reshape needs at most one of r/c to be -1");
  }
  if (r == -1) {
    if (c <= 0 || total % (size_t)c != 0) {
      return FailValue(api, "reshape: invalid dimensions");
    }
    r = (int64_t)(total / (size_t)c);
  } else if (c == -1) {
    if (r <= 0 || total % (size_t)r != 0) {
      return FailValue(api, "reshape: invalid dimensions");
    }
    c = (int64_t)(total / (size_t)r);
  }
  if (r <= 0 || c <= 0 || (size_t)(r * c) != total) {
    return FailValue(api, "reshape: size mismatch");
  }
  NdArray *out = Clone(self);
  // reshape back to 1D when r==1 or c==1
  if (r == 1) {
    out->ndim = 1;
    out->rows = (size_t)c;
    out->cols = 1;
  } else if (c == 1) {
    out->ndim = 1;
    out->rows = (size_t)r;
    out->cols = 1;
  } else {
    out->ndim = 2;
    out->rows = (size_t)r;
    out->cols = (size_t)c;
  }
  return MakeNdArrayObject(api, out);
}

LangSlot NdArrayInverse(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  NdArray *self = GetSelf(data);
  // Reader op: shared for the whole data access.
  std::shared_lock<std::shared_mutex> rlock = LockRead(self);
  if (self == nullptr) {
    return FailType(api, "inverse called on invalid ndarray");
  }
  if (self->ndim != 2 || self->rows != self->cols || self->rows == 0) {
    return FailValue(api, "inverse requires a non-empty square matrix");
  }
  size_t n = self->rows;
  std::vector<double> a = self->data;
  std::vector<double> inv(n * n, 0.0);
  for (size_t i = 0; i < n; i++) {
    inv[i * n + i] = 1.0;
  }
  for (size_t col = 0; col < n; col++) {
    size_t pivot = col;
    double best = std::fabs(a[col * n + col]);
    for (size_t row = col + 1; row < n; row++) {
      double v = std::fabs(a[row * n + col]);
      if (v > best) {
        best = v;
        pivot = row;
      }
    }
    if (best == 0.0) {
      // Exact-zero pivot column: singular. A fixed 1e-12 floor misjudged
      // legitimately invertible small-scale matrices (1e-20 scale).
      return FailArith(api, "inverse: matrix is singular");
    }
    if (pivot != col) {
      for (size_t j = 0; j < n; j++) {
        std::swap(a[col * n + j], a[pivot * n + j]);
        std::swap(inv[col * n + j], inv[pivot * n + j]);
      }
    }
    double d = a[col * n + col];
    for (size_t j = 0; j < n; j++) {
      a[col * n + j] /= d;
      inv[col * n + j] /= d;
    }
    for (size_t row = 0; row < n; row++) {
      if (row == col) {
        continue;
      }
      double f = a[row * n + col];
      if (f == 0.0) {
        continue;
      }
      for (size_t j = 0; j < n; j++) {
        a[row * n + j] -= f * a[col * n + j];
        inv[row * n + j] -= f * inv[col * n + j];
      }
    }
  }
  NdArray *out = new NdArray();
  out->ndim = 2;
  out->rows = n;
  out->cols = n;
  out->data = std::move(inv);
  return MakeNdArrayObject(api, out);
}

LangSlot NdArrayDet(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  NdArray *self = GetSelf(data);
  // Reader op: shared for the whole data access.
  std::shared_lock<std::shared_mutex> rlock = LockRead(self);
  if (self == nullptr) {
    return FailType(api, "det called on invalid ndarray");
  }
  if (self->ndim != 2 || self->rows != self->cols || self->rows == 0) {
    return FailValue(api, "det requires a non-empty square matrix");
  }
  size_t n = self->rows;
  std::vector<double> a = self->data;
  double det = 1.0;
  for (size_t col = 0; col < n; col++) {
    size_t pivot = col;
    double best = std::fabs(a[col * n + col]);
    for (size_t row = col + 1; row < n; row++) {
      double v = std::fabs(a[row * n + col]);
      if (v > best) {
        best = v;
        pivot = row;
      }
    }
    if (best == 0.0) {
      return api->MakeFloat(api, 0.0);
    }
    if (pivot != col) {
      for (size_t j = 0; j < n; j++) {
        std::swap(a[col * n + j], a[pivot * n + j]);
      }
      det = -det;
    }
    double d = a[col * n + col];
    det *= d;
    for (size_t row = col + 1; row < n; row++) {
      double f = a[row * n + col] / d;
      if (f == 0.0) {
        continue;
      }
      for (size_t j = col; j < n; j++) {
        a[row * n + j] -= f * a[col * n + j];
      }
    }
  }
  return api->MakeFloat(api, det);
}

// Binary elementwise ops with broadcasting:
//   arr op scalar | arr op same-shape arr | 2D op 1D row (len == cols)
typedef enum {
  OP_ADD,
  OP_SUB,
  OP_MUL,
  OP_DIV,
} BinOp;

static LangSlot DoBinary(LangModuleApi *api, const NdArray *self, BinOp op, const LangSlot *other) {
  // Validate first, then clone (avoid leaking the clone on error paths).
  const NdArray *b = nullptr;
  double scalar = 0.0;
  bool isScalar = (other->type == LANG_SLOT_INT || other->type == LANG_SLOT_FLOAT);
  if (isScalar) {
    scalar = GetNum(other, 1, 0, 0.0);
  } else {
    b = GetArrayArg(api, *other);
    if (b == nullptr) {
      return FailType(api, "binary op expects a number or ndarray");
    }
    bool rowBroadcast = (self->ndim == 2 && b->ndim == 1 && b->rows == self->cols);
    bool sameShape = (self->ndim == b->ndim && self->rows == b->rows && self->cols == b->cols);
    if (!rowBroadcast && !sameShape) {
      return FailValue(api, "binary op: shape mismatch");
    }
  }

  NdArray *out = Clone(self);
  if (isScalar) {
    double s = scalar;
    if (op == OP_DIV && s == 0.0) {
      delete out;
      return FailArith(api, "div: division by zero");
    }
    for (size_t i = 0; i < out->data.size(); i++) {
      double v = out->data[i];
      switch (op) {
        case OP_ADD:
          out->data[i] = v + s;
          break;
        case OP_SUB:
          out->data[i] = v - s;
          break;
        case OP_MUL:
          out->data[i] = v * s;
          break;
        case OP_DIV:
          out->data[i] = v / s;
          break;
      }
    }
    return MakeNdArrayObject(api, out);
  }
  // Row broadcast: 2D (m,n) op 1D (n,)
  if (self->ndim == 2 && b->ndim == 1 && b->rows == self->cols) {
    if (op == OP_DIV) {
      for (double s : b->data) {
        if (s == 0.0) {
          delete out;
          return FailArith(api, "div: division by zero");
        }
      }
    }
    for (size_t i = 0; i < self->rows; i++) {
      for (size_t j = 0; j < self->cols; j++) {
        double a = out->data[i * self->cols + j];
        double s = b->data[j];
        switch (op) {
          case OP_ADD:
            out->data[i * self->cols + j] = a + s;
            break;
          case OP_SUB:
            out->data[i * self->cols + j] = a - s;
            break;
          case OP_MUL:
            out->data[i * self->cols + j] = a * s;
            break;
          case OP_DIV:
            out->data[i * self->cols + j] = a / s;
            break;
        }
      }
    }
    return MakeNdArrayObject(api, out);
  }
  // Elementwise same-shape
  if (op == OP_DIV) {
    for (double s : b->data) {
      if (s == 0.0) {
        delete out;
        return FailArith(api, "div: division by zero");
      }
    }
  }
  // Elementwise same-shape
  for (size_t i = 0; i < out->data.size(); i++) {
    double a = out->data[i];
    double s = b->data[i];
    switch (op) {
      case OP_ADD:
        out->data[i] = a + s;
        break;
      case OP_SUB:
        out->data[i] = a - s;
        break;
      case OP_MUL:
        out->data[i] = a * s;
        break;
      case OP_DIV:
        out->data[i] = a / s;
        break;
    }
  }
  return MakeNdArrayObject(api, out);
}

LangSlot NdArrayAdd(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  NdArray *self = GetSelf(data);
  // Reader op: shared for the whole data access.
  std::shared_lock<std::shared_mutex> rlock = LockRead(self);
  if (self == nullptr || argc < 1) {
    return FailType(api, "add expects an argument");
  }
  return DoBinary(api, self, OP_ADD, &args[0]);
}

LangSlot NdArraySub(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  NdArray *self = GetSelf(data);
  // Reader op: shared for the whole data access.
  std::shared_lock<std::shared_mutex> rlock = LockRead(self);
  if (self == nullptr || argc < 1) {
    return FailType(api, "sub expects an argument");
  }
  return DoBinary(api, self, OP_SUB, &args[0]);
}

LangSlot NdArrayMul(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  NdArray *self = GetSelf(data);
  // Reader op: shared for the whole data access.
  std::shared_lock<std::shared_mutex> rlock = LockRead(self);
  if (self == nullptr || argc < 1) {
    return FailType(api, "mul expects an argument");
  }
  return DoBinary(api, self, OP_MUL, &args[0]);
}

LangSlot NdArrayDiv(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  NdArray *self = GetSelf(data);
  // Reader op: shared for the whole data access.
  std::shared_lock<std::shared_mutex> rlock = LockRead(self);
  if (self == nullptr || argc < 1) {
    return FailType(api, "div expects an argument");
  }
  return DoBinary(api, self, OP_DIV, &args[0]);
}

LangSlot NdArraySum(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  NdArray *self = GetSelf(data);
  // Reader op: shared for the whole data access.
  std::shared_lock<std::shared_mutex> rlock = LockRead(self);
  if (self == nullptr) {
    return FailType(api, "sum called on invalid ndarray");
  }
  double acc = 0.0;
  for (double v : self->data) {
    acc += v;
  }
  return api->MakeFloat(api, acc);
}

LangSlot NdArrayMean(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  NdArray *self = GetSelf(data);
  // Reader op: shared for the whole data access.
  std::shared_lock<std::shared_mutex> rlock = LockRead(self);
  if (self == nullptr || self->data.empty()) {
    return FailValue(api, "mean called on invalid or empty ndarray");
  }
  double acc = 0.0;
  for (double v : self->data) {
    acc += v;
  }
  return api->MakeFloat(api, acc / (double)self->data.size());
}

LangSlot NdArrayMax(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  NdArray *self = GetSelf(data);
  // Reader op: shared for the whole data access.
  std::shared_lock<std::shared_mutex> rlock = LockRead(self);
  if (self == nullptr || self->data.empty()) {
    return FailValue(api, "max called on invalid or empty ndarray");
  }
  double best = self->data[0];
  for (double v : self->data) {
    if (std::isnan(v)) {
      return api->MakeFloat(api, v);  // NaN propagates (numpy semantics)
    }
    if (v > best) {
      best = v;
    }
  }
  return api->MakeFloat(api, best);
}

LangSlot NdArrayMin(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  NdArray *self = GetSelf(data);
  // Reader op: shared for the whole data access.
  std::shared_lock<std::shared_mutex> rlock = LockRead(self);
  if (self == nullptr || self->data.empty()) {
    return FailValue(api, "min called on invalid or empty ndarray");
  }
  double best = self->data[0];
  for (double v : self->data) {
    if (std::isnan(v)) {
      return api->MakeFloat(api, v);  // NaN propagates (numpy semantics)
    }
    if (v < best) {
      best = v;
    }
  }
  return api->MakeFloat(api, best);
}

LangSlot NdArrayAbs(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  NdArray *self = GetSelf(data);
  // Reader op: shared for the whole data access.
  std::shared_lock<std::shared_mutex> rlock = LockRead(self);
  if (self == nullptr) {
    return FailType(api, "abs called on invalid ndarray");
  }
  NdArray *out = Clone(self);
  for (auto &v : out->data) {
    v = std::fabs(v);
  }
  return MakeNdArrayObject(api, out);
}

LangSlot NdArraySqrt(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  NdArray *self = GetSelf(data);
  // Reader op: shared for the whole data access.
  std::shared_lock<std::shared_mutex> rlock = LockRead(self);
  if (self == nullptr) {
    return FailType(api, "sqrt called on invalid ndarray");
  }
  NdArray *out = Clone(self);
  for (auto &v : out->data) {
    v = std::sqrt(v);
  }
  return MakeNdArrayObject(api, out);
}

// ============================================================
// New methods
// ============================================================

// norm([p]) — Lp norm, default p=2
LangSlot NdArrayNorm(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  NdArray *self = GetSelf(data);
  // Reader op: shared for the whole data access.
  std::shared_lock<std::shared_mutex> rlock = LockRead(self);
  if (self == nullptr) {
    return FailType(api, "norm called on invalid ndarray");
  }
  double p = 2.0;
  if (argc >= 1) {
    if (args[0].type == LANG_SLOT_INT) {
      p = static_cast<double>(args[0].value.intVal);
    } else if (args[0].type == LANG_SLOT_FLOAT) {
      p = args[0].value.floatVal;
    } else {
      return FailType(api, "norm: p must be a number");
    }
  }
  if (p < 1) {
    return FailValue(api, "norm: p must be >= 1");
  }
  double acc = 0.0;
  for (double v : self->data) {
    acc += std::pow(std::fabs(v), p);
  }
  return api->MakeFloat(api, std::pow(acc, 1.0 / p));
}

// trace() — sum of diagonal (square matrix)
LangSlot NdArrayTrace(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  NdArray *self = GetSelf(data);
  // Reader op: shared for the whole data access.
  std::shared_lock<std::shared_mutex> rlock = LockRead(self);
  if (self == nullptr || self->ndim != 2 || self->rows != self->cols) {
    return FailValue(api, "trace requires a square matrix");
  }
  double acc = 0.0;
  for (size_t i = 0; i < self->rows; i++) {
    acc += self->data[i * self->cols + i];
  }
  return api->MakeFloat(api, acc);
}

// Exclusive locks on a buffer and the mirrors of its writes, acquired
// together so two mutating calls on mirrored arrays cannot lock them in
// opposite orders. Set once at construction, the mirror pointers are read
// before the locks are taken.
struct MirrorLocks {
  std::unique_lock<std::shared_mutex> selfLock;
  NdArray *mirrorT;
  NdArray *mirrorC;

  explicit MirrorLocks(NdArray *a) : selfLock(a->mu, std::defer_lock), mirrorT(a->mirrorT), mirrorC(a->mirrorC) {
    std::unique_lock<std::shared_mutex> lockT, lockC;
    if (mirrorT != nullptr) {
      lockT = std::unique_lock<std::shared_mutex>(mirrorT->mu, std::defer_lock);
    }
    if (mirrorC != nullptr) {
      lockC = std::unique_lock<std::shared_mutex>(mirrorC->mu, std::defer_lock);
    }
    if (mirrorT != nullptr && mirrorC != nullptr) {
      std::lock(selfLock, lockT, lockC);
    } else if (mirrorT != nullptr) {
      std::lock(selfLock, lockT);
    } else if (mirrorC != nullptr) {
      std::lock(selfLock, lockC);
    } else {
      selfLock.lock();
    }
  }
};

// Write v at (i, j) of the locked buffer and at the matching positions of
// its mirrors: the same-layout mirror stores it at (i, j), the transposed
// one at (j, i). A 1D buffer has cols == 1 and both positions coincide.
static void WriteMirrored(const MirrorLocks &locks, NdArray *self, size_t i, size_t j, double v) {
  self->data[i * self->cols + j] = v;
  if (locks.mirrorC != nullptr) {
    locks.mirrorC->data[i * self->cols + j] = v;
  }
  if (locks.mirrorT != nullptr) {
    locks.mirrorT->data[j * self->rows + i] = v;
  }
}

// fill(val) — in-place fill
LangSlot NdArrayFill(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  NdArray *self = GetSelf(data);
  // fill/set mutates the buffer and its mirrors: exclusive for the whole op.
  MirrorLocks locks(self);
  if (self == nullptr || argc < 1 || (args[0].type != LANG_SLOT_INT && args[0].type != LANG_SLOT_FLOAT)) {
    return FailType(api, "fill requires a numeric argument");
  }
  double v = args[0].type == LANG_SLOT_INT ? static_cast<double>(args[0].value.intVal) : args[0].value.floatVal;
  for (auto &x : self->data) {
    x = v;
  }
  if (locks.mirrorC != nullptr) {
    for (auto &x : locks.mirrorC->data) {
      x = v;
    }
  }
  if (locks.mirrorT != nullptr) {
    for (auto &x : locks.mirrorT->data) {
      x = v;
    }
  }
  return api->MakeVoid(api);
}

// flatten() — copy as 1D
LangSlot NdArrayFlatten(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  NdArray *self = GetSelf(data);
  // Reader op: shared for the whole data access.
  std::shared_lock<std::shared_mutex> rlock = LockRead(self);
  if (self == nullptr) {
    return FailType(api, "flatten called on invalid ndarray");
  }
  NdArray *out = new NdArray();
  out->ndim = 1;
  out->rows = self->data.size();
  out->cols = 1;
  out->data = self->data;
  return MakeNdArrayObject(api, out);
}

// copy() — deep copy
LangSlot NdArrayCopy(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  NdArray *self = GetSelf(data);
  // Reader op: shared for the whole data access.
  std::shared_lock<std::shared_mutex> rlock = LockRead(self);
  if (self == nullptr) {
    return FailType(api, "copy called on invalid ndarray");
  }
  return MakeNdArrayObject(api, Clone(self));
}

// at(i[, j]) — element access with bounds check
LangSlot NdArrayAt(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  NdArray *self = GetSelf(data);
  // Reader op: shared for the whole data access.
  std::shared_lock<std::shared_mutex> rlock = LockRead(self);
  if (self == nullptr || argc < 1 || args[0].type != LANG_SLOT_INT) {
    return FailType(api, "at requires integer index");
  }
  int64_t i = args[0].value.intVal;
  if (self->ndim == 1) {
    if (i < 0 || (size_t)i >= self->rows) {
      return FailValue(api, "at: index out of range");
    }
    return api->MakeFloat(api, self->data[(size_t)i]);
  }
  // 2D: at(i, j)
  if (argc < 2 || args[1].type != LANG_SLOT_INT) {
    return FailType(api, "at on a 2D array requires (i, j)");
  }
  int64_t j = args[1].value.intVal;
  if (i < 0 || (size_t)i >= self->rows || j < 0 || (size_t)j >= self->cols) {
    return FailValue(api, "at: index out of range");
  }
  return api->MakeFloat(api, self->data[(size_t)i * self->cols + (size_t)j]);
}

// set(i[, j], val) — element assignment with bounds check
LangSlot NdArraySet(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  NdArray *self = GetSelf(data);
  // set mutates the buffer and its mirrors: exclusive for the whole op.
  MirrorLocks locks(self);
  if (self == nullptr || args[0].type != LANG_SLOT_INT) {
    return FailType(api, "set requires (index, value)");
  }
  if (self->ndim == 1 && argc != 2) {
    // A 1D set(i, j, val) silently wrote args[1] and dropped val.
    return FailType(api, "set on a 1D array requires (index, value)");
  }
  auto toDouble = [](const LangSlot &s) {
    return s.type == LANG_SLOT_INT ? static_cast<double>(s.value.intVal) : s.value.floatVal;
  };
  bool valIsNum = (args[argc - 1].type == LANG_SLOT_INT || args[argc - 1].type == LANG_SLOT_FLOAT);
  if (!valIsNum) {
    return FailType(api, "set: value must be numeric");
  }
  if (self->ndim == 1) {
    int64_t i = args[0].value.intVal;
    if (i < 0 || (size_t)i >= self->rows) {
      return FailValue(api, "set: index out of range");
    }
    WriteMirrored(locks, self, (size_t)i, 0, toDouble(args[1]));
    return api->MakeVoid(api);
  }
  // 2D: set(i, j, val)
  if (argc < 3 || args[1].type != LANG_SLOT_INT) {
    return FailType(api, "set on a 2D array requires (i, j, value)");
  }
  int64_t i = args[0].value.intVal;
  int64_t j = args[1].value.intVal;
  if (i < 0 || (size_t)i >= self->rows || j < 0 || (size_t)j >= self->cols) {
    return FailValue(api, "set: index out of range");
  }
  WriteMirrored(locks, self, (size_t)i, (size_t)j, toDouble(args[2]));
  return api->MakeVoid(api);
}

// row(i) — extract row as 1D ndarray
LangSlot NdArrayRow(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  NdArray *self = GetSelf(data);
  // Reader op: shared for the whole data access.
  std::shared_lock<std::shared_mutex> rlock = LockRead(self);
  if (self == nullptr || self->ndim != 2 || argc < 1 || args[0].type != LANG_SLOT_INT) {
    return FailType(api, "row requires an integer index on a 2D array");
  }
  int64_t i = args[0].value.intVal;
  if (i < 0 || (size_t)i >= self->rows) {
    return FailValue(api, "row: index out of range");
  }
  NdArray *out = new NdArray();
  out->ndim = 1;
  out->rows = self->cols;
  out->cols = 1;
  out->data.assign(self->data.begin() + i * self->cols, self->data.begin() + (i + 1) * self->cols);
  return MakeNdArrayObject(api, out);
}

// col(j) — extract column as 1D ndarray
LangSlot NdArrayCol(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  NdArray *self = GetSelf(data);
  // Reader op: shared for the whole data access.
  std::shared_lock<std::shared_mutex> rlock = LockRead(self);
  if (self == nullptr || self->ndim != 2 || argc < 1 || args[0].type != LANG_SLOT_INT) {
    return FailType(api, "col requires an integer index on a 2D array");
  }
  int64_t j = args[0].value.intVal;
  if (j < 0 || (size_t)j >= self->cols) {
    return FailValue(api, "col: index out of range");
  }
  NdArray *out = new NdArray();
  out->ndim = 1;
  out->rows = self->rows;
  out->cols = 1;
  out->data.resize(self->rows);
  for (size_t i = 0; i < self->rows; i++) {
    out->data[i] = self->data[i * self->cols + (size_t)j];
  }
  return MakeNdArrayObject(api, out);
}

// apply(fn) — element-wise ALang function application
LangSlot NdArrayApply(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  NdArray *self = GetSelf(data);
  // Reader op: shared for the whole data access.
  std::shared_lock<std::shared_mutex> rlock = LockRead(self);
  if (self == nullptr || argc < 1 || (args[0].type != LANG_SLOT_FUNCTION && args[0].type != LANG_SLOT_PTR)) {
    return FailType(api, "apply requires a function argument");
  }
  LangSlot fn{};
  api->Retain(api, args[0], &fn);
  std::unique_ptr<NdArray> out(Clone(self));
  // A user callback failure (TypeError from the callee, budget errors) no
  // longer crosses the boundary as a C++ exception: the nested Call
  // reports it as the current call's pending error, which apply reads here
  // (the read consumes the report) and re-reports so the VM raises it at the
  // outer boundary with the original type and message - FailType would mask
  // it with TypeError. The clone and the function reference are freed on
  // the way out.
  LangErrorInfo info{};
  bool callbackFailed = false;
  for (size_t i = 0; i < out->data.size(); i++) {
    LangSlot arg = api->MakeFloat(api, out->data[i]);
    LangSlot r = api->Call(api, fn, &arg, 1);
    if (api->PendingError(api, &info)) {
      callbackFailed = true;
      break;
    }
    if (r.type == LANG_SLOT_INT) {
      out->data[i] = static_cast<double>(r.value.intVal);
    } else if (r.type == LANG_SLOT_FLOAT) {
      out->data[i] = r.value.floatVal;
    } else {
      api->Release(api, fn);
      return FailType(api, "apply: function must return a number");
    }
  }
  api->Release(api, fn);
  if (callbackFailed) {
    RaiseErrEx(api, info.typeName, info.msg, info.attrNames, info.attrValues, info.attrCount);
  }
  return MakeNdArrayObject(api, out.release());
}

LangSlot NdArrayFinalize(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)api;
  (void)args;
  (void)argc;
  NdArray *ctx = GetSelf(data);
  if (ctx != nullptr) {
    delete ctx;
  }
  return api->MakeVoid(api);
}
