/**
 * Copyright 2024 ZQH
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 * http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#ifndef __VM_SLOT_H__
#define __VM_SLOT_H__

#ifdef _WIN32
// windows.h (pulled in ahead of this header by runtime/kernel_lib.h via the
// executor chain) defines GetObject as the wingdi macro GetObjectA/W. The
// Slot object accessor below shares the name; drop the macro so the member
// keeps its name regardless of include order. Nothing in the tree calls the
// Win32 GetObjectA entry point.
#if defined(GetObject)
#undef GetObject
#endif
#endif

// Value-layer primitives extracted from vm.h: the NaN-boxed Slot type,
// its heap extensions (CallableExt/NativeFuncExt), the SlotStack
// operand-stack container and the SlotHash/SlotEqual container support.
// vm.h includes this header; prefer it over the vm.h umbrella.

#include "common/platform.h"
#include "ops/ops_name.h"
#include "vm/intrinsic.h"
#include "vm/gc.h"
#include "vm/gc_weak.h"

#include <cstring>
#include <iterator>
#include <limits>
#include <new>
#include <sstream>
#include <string>
#include <vector>

namespace lang {
namespace vm {

struct Object;
struct Iterator;
struct HeapFrame;
struct ExceptionInfo;
struct Upvalue;

enum SlotType {
  SlotInvalid,

  // Function, graph or class.
  SlotFunction,
  SlotGraph,
  SlotClass,
  SlotModule,
  SlotObject,  // Object instance with attributes

  // Data type.
  SlotBool,
  SlotInt,
  SlotFloat,
  SlotString,
  SlotBytes,
  SlotPtr,

  // Extension type.
  SlotTensor,
  SlotVoid,

  // Intrinsic function.
  SlotOps,
  SlotIntrinsic,

  // Type descriptor.
  SlotTypeType,

  // Coroutine handle.
  SlotCoro,

  // Native C function (from .so module).
  SlotNativeFunc,

  // Exception info (caught exception metadata).
  SlotException,

  // Native class (C++ registered).
  SlotNativeClass,

  // Lazy iterator (iter/next protocol).
  SlotIterator,

  SlotEnd
};

struct ExceptionInfo;  // Forward declaration (defined below)

// Heap-allocated extension for SlotFunction/Graph/Class.
// NOT GC-managed - uses manual refcounting.
struct CallableExt {
  // Atomic so refcounts stay correct once a class/function slot is shared
  // across scheduler threads (e.g. a function-local class reaching module
  // attrs, retained by the main coroutine's module-root sync while the
  // owning coroutine releases it on a worker). Mirrors GcHeader::refcount.
  std::atomic<int> refcount{1};
  ssize_t codeIndex;            // Index into codes_ (was value.offset)
  Object *module;               // Defining module (was ext.funcExt_.module_)
  Upvalue **upvalues;           // Closure upvalues (was ext.funcExt_.upvalues_)
  int upvalueCount{0};          // Number of live entries in upvalues
  bool traceInProgress{false};  // Guards GC marking against closure upvalue cycles
  // Weak-reference flag word, mirroring the GcHeader weak bits: kWeakReferedBit
  // goes up on the first attach and lets the hot release path skip the
  // registry for callables nobody weak-referenced; kWeakDyingFlag goes up
  // under the shard lock before the clear, so concurrent upgrades decline
  // before the delete.
  std::atomic<uint32_t> weakFlags{0};

  void retain() { refcount.fetch_add(1, std::memory_order_relaxed); }
  void release() {
    // fetch_sub is the ownership transfer; acq_rel orders the delete below
    // against concurrent observers of the object.
    if (refcount.fetch_sub(1, std::memory_order_acq_rel) == 1) {
      if ((weakFlags.load(std::memory_order_acquire) & kWeakReferedBit) != 0) {
        WeakRegistry::ClearCallable(this);
      }
      delete this;
    }
  }
  ~CallableExt();
};

// Heap-allocated extension for SlotNativeFunc.
// NOT GC-managed - uses manual refcounting.
struct NativeFuncExt {
  // Atomic: native function slots cross scheduler threads with the shared
  // parallel-runtime heap; same reasoning as CallableExt::refcount.
  std::atomic<int> refcount{1};
  void *func;    // Native C function pointer (was value.addr)
  void *api;     // LangModuleApi* (was ext.nativeExt_.api_)
  void *data;    // Context pointer bound at registration, handed to the function
  int argCount;  // (was ext.nativeExt_.argCount_)
  // Parameter names in declaration order, copied from the registration row. Empty when
  // the native was registered without names - keyword-arg calls then fail.
  std::vector<std::string> argNames;
  // Capability-gate identity: the owning module namespace and the registered
  // function name, stamped once at registration (module_api.cc). The gate
  // layer maps (module, function) onto capability checks at call time.
  std::string capModule;
  std::string capFunc;

  void retain() { refcount.fetch_add(1, std::memory_order_relaxed); }
  void release() {
    if (refcount.fetch_sub(1, std::memory_order_acq_rel) == 1) {
      delete this;
    }
  }
};

// Two's-complement wraparound int64 arithmetic. Signed + and - overflow is
// C++ UB; now that full int64 values exist (heap-boxed kTagInt64Box), any
// int arithmetic can wrap, so all int add/sub paths go through these.
static constexpr int64_t AddWrap64(int64_t a, int64_t b) {
  return static_cast<int64_t>(static_cast<uint64_t>(a) + static_cast<uint64_t>(b));
}
static constexpr int64_t SubWrap64(int64_t a, int64_t b) {
  return static_cast<int64_t>(static_cast<uint64_t>(a) - static_cast<uint64_t>(b));
}
static constexpr int64_t MulWrap64(int64_t a, int64_t b) {
  return static_cast<int64_t>(static_cast<uint64_t>(a) * static_cast<uint64_t>(b));
}
struct Slot {
  uint64_t data_;

  // ---------------------- NaN-boxing encoding --------------------------
  // NaN-exponent (0x7FF) tagged values:
  //   bits[63:48] = type tag (0xFFF0-0xFFFF, sign=1 + exp=0x7FF + top4mantissa)
  //   bits[47:0]  = type-specific payload
  //
  // Non-NaN values (exponent != 0x7FF):
  //   Raw IEEE 754 double (any finite double, including zero/subnormals)
  //
  // NaN/Inf doubles (exponent == 0x7FF, not tagged):
  //   Any NaN/infinity bit pattern that doesn't collide with our tags.
  //   Collision risk is negligible - our tags use 0xFFFx (sign=1) + specific
  //   mantissa patterns; positive NaNs (sign=0) never collide.
  //
  // Int encoding: kTagInt = 0xFFFC << 48, payload = signed 47-bit value
  //   (bit 47 = sign, bits[46:0] = magnitude). Range: -2^46 .. 2^46-1
  //   (+/-~7e13). This is the standard NaN-boxing tradeoff vs 63-bit raw int.
  //
  // Int64 escape: kTagInt64Box = 0x7FFC << 48 (POSITIVE-NaN tag range, the
  //   only free tag space - all 16 sign=1 patterns are taken). Payload is a
  //   48-bit pointer to a GC-managed GcBytes holding the full 8-byte int64.
  //   Safety relies on two invariants:
  //   1. Slot::Float canonicalizes every NaN to +nan (0x7FF8...), so no real
  //      double ever carries the 0x7FFC top-16 pattern.
  //   2. GcBytes with refcount > 0 survive sweep even when unmarked, so a box
  //      held only in C++ locals (invisible to GC roots) stays alive.
  //
  // On ARM (AArch64/AArch32): the FPCR DNM bit must be disabled at startup
  // (via fpsetmask or MSR) to prevent hardware from zeroing tagged-pointer
  // NaN payloads.  The OS must NOT reset this register across context switches.
  // ----------------------------------------------------------------------

  static constexpr uint64_t kIntTag = 1ULL;  // reserved constant, not used as a bit test
  static constexpr uint64_t kExpMask = 0x7FF0000000000000ULL;
  static constexpr uint64_t kMantMask = 0x000FFFFFFFFFFFFFULL;
  static constexpr uint64_t kTopMask = 0xFFFF000000000000ULL;
  static constexpr uint64_t kTagHigh = 0xFFF0000000000000ULL;
  static constexpr uint64_t kIntSignBit = 1ULL << 47;

  // Inline Int47 range: bit 47 is the payload sign bit (GetInt sign-extends
  // from it), so values outside [-2^47, 2^47-1] must be heap-boxed.
  static constexpr int64_t kInt47Min = -(1LL << 47);
  static constexpr int64_t kInt47Max = (1LL << 47) - 1;

  // Sub-tag for kTagMisc (bits[47:44] = sub-type, bits[43:0] = payload)
  static constexpr uint64_t kSubTagShift = 44;
  static constexpr uint64_t kSubTagMask = 0xFULL << kSubTagShift;
  static constexpr uint64_t kSubPayloadMask = (1ULL << kSubTagShift) - 1;

  // Payload mask for pointer types (upper 16 bits = tag, lower 48 = pointer)
  static constexpr uint64_t kPtrMask = (1ULL << 48) - 1;

  // Primary tags (top 16 bits of NaN-boxed value)
  enum TagValue : uint64_t {
    kTagMisc = 0xFFF0ULL << 48,            // sub-tagged non-pointer values
    kTagObject = 0xFFF1ULL << 48,          // + Object*   (incl. list/dict/set)
    kTagString = 0xFFF2ULL << 48,          // + GcString*
    kTagFunction = 0xFFF3ULL << 48,        // + CallableExt*
    kTagGraph = 0xFFF4ULL << 48,           // + CallableExt*
    kTagClass = 0xFFF5ULL << 48,           // + CallableExt*
    kTagNativeFunc = 0xFFF6ULL << 48,      // + NativeFuncExt*
    kTagCoro = 0xFFF7ULL << 48,            // + HeapFrame*
    kTagException = 0xFFF8ULL << 48,       // + ExceptionInfo*
    kTagTypeType = 0xFFF9ULL << 48,        // + GcString* (type descriptor)
    kTagPtr = 0xFFFAULL << 48,             // + void* (raw opaque pointer)
    kTagTensor = 0xFFFBULL << 48,          // + void* or Object* (tensor data)
    kTagInt = 0xFFFCULL << 48,             // + Int47 (signed 47-bit)
    kTagInt64Box = 0x7FFCULL << 48,        // + GcBytes* holding full 8-byte int64
    kTagInternedString = 0xFFFDULL << 48,  // + GcString* (borrowed ref, no GcRef/GcUnref)
    kTagBytes = 0xFFFEULL << 48,           // + GcBytes*
    kTagIterator = 0xFFFFULL << 48,        // + Iterator* (lazy iterator)
  };

  // Sub-tags for kTagMisc (bits[47:44])
  enum SubTagValue : uint64_t {
    kSubInvalid = 0,
    kSubEnd = 1,
    kSubVoid = 2,
    kSubBoolFalse = 3,
    kSubBoolTrue = 4,
    kSubOps = 5,          // payload = ops::Op      in bits[7:0]
    kSubIntrinsic = 6,    // payload = IntrinsicType in bits[7:0]
    kSubNativeClass = 7,  // payload = class index   in bits[43:0]
    kSubNegInf = 8,       // sentinel: IEEE -inf (its bits collide with kTagMisc/kSubInvalid)
  };

  // Sentinel encoding for IEEE negative infinity, whose raw bits
  // (0xFFF0000000000000) collide with kTagMisc/kSubInvalid/0. Stored as
  // kTagMisc + kSubNegInf; IsDouble/GetFloat/Slot::Float translate it.
  static constexpr uint64_t kNegInfSentinel = kTagMisc | (static_cast<uint64_t>(kSubNegInf) << kSubTagShift);

  // -------------------- constructors / lifecycle -----------------------

  Slot() { data_ = kTagMisc; }

  static void RawClear(Slot &s) { s.data_ = kTagMisc; }

  // Release manually-refcounted extensions (CallableExt/NativeFuncExt) held in
  // the slot, then RawClear. Used by GC sweep paths (UnrefChildSlots/
  // ClearChildSlots) which must not run Slot destructors (to avoid GcUnref
  // chains), but still need to release non-GC extensions to prevent leaks.
  static void ReleaseAndClear(Slot &s) {
    uint64_t tag = s.data_ & kTopMask;
    if (tag == kTagFunction || tag == kTagGraph || tag == kTagClass) {
      auto *c = reinterpret_cast<CallableExt *>(s.data_ & kPtrMask);
      if (c != nullptr) {
        c->release();
      }
    } else if (tag == kTagNativeFunc) {
      auto *f = reinterpret_cast<NativeFuncExt *>(s.data_ & kPtrMask);
      if (f != nullptr) {
        f->release();
      }
    }
    s.data_ = kTagMisc;
  }

  static GcHeader *GcHeaderFromData(uint64_t raw) {
    uint64_t tag = raw & kTopMask;
    switch (tag) {
      case kTagObject:
      case kTagCoro:
      case kTagException:
      case kTagIterator:
        return reinterpret_cast<GcHeader *>(raw & kPtrMask);
      case kTagString:
      case kTagTypeType:
      case kTagBytes:
        return reinterpret_cast<GcHeader *>(raw & kPtrMask);
      case kTagFunction:
      case kTagGraph:
      case kTagClass: {
        auto *c = reinterpret_cast<CallableExt *>(raw & kPtrMask);
        if (c && c->module) {
          return reinterpret_cast<GcHeader *>(c->module);
        }
        return nullptr;
      }
      default:
        return nullptr;
    }
  }

  explicit Slot(uint64_t raw) : data_(raw) {}

  // NOTE: always_inline matters here - this check runs on every Slot
  // copy/destroy. perf showed that without it GCC splits this into a
  // partial-inlining clone and the extra call/compare costs ~7% of cycles on
  // integer-heavy benchmarks.
  __attribute__((always_inline)) static constexpr bool IsStorelessTag(uint64_t tag) {
    // Hot first test: inline ints are the overwhelming majority of slots.
    if (tag == kTagInt) {
      return true;
    }
    // kTagInt64Box (0x7FFC, positive-NaN range) is NOT storeless: it holds a
    // GcRef'd GcBytes box and must fall through to the slow ref paths. It
    // lives inside the numeric range covered by `tag <= kTagHigh` (raw
    // doubles / positive NaN patterns), so it is excluded explicitly.
    return (tag <= kTagHigh && tag != kTagInt64Box) || tag == kTagInternedString || tag == kTagPtr || tag == kTagTensor;
  }

  __attribute__((always_inline)) ~Slot() {
    if (IsStorelessTag(data_ & kTopMask)) {
      return;
    }
    SlotDestroySlow();
  }

  __attribute__((always_inline)) Slot(const Slot &other) : data_(other.data_) {
    if (IsStorelessTag(data_ & kTopMask)) {
      return;
    }
    SlotCopySlow();
  }

  Slot(Slot &&other) noexcept : data_(other.data_) {
    other.data_ = kTagMisc;  // SlotInvalid
  }

  __attribute__((always_inline)) Slot &operator=(const Slot &other) {
    if (this == &other) {
      return *this;
    }
    if (IsStorelessTag(data_ & kTopMask) && IsStorelessTag(other.data_ & kTopMask)) {
      data_ = other.data_;
      return *this;
    }
    SlotAssignSlow(other.data_);
    return *this;
  }

  __attribute__((always_inline)) Slot &operator=(Slot &&other) noexcept {
    if (this == &other) {
      return *this;
    }
    if (IsStorelessTag(data_ & kTopMask) && IsStorelessTag(other.data_ & kTopMask)) {
      data_ = other.data_;
      other.data_ = kTagMisc;
      return *this;
    }
    SlotMoveAssignSlow(other.data_);
    other.data_ = kTagMisc;
    return *this;
  }

 private:
  // NOTE: SlotDestroySlow/SlotCopySlow/SlotAssignSlow/SlotMoveAssignSlow are
  // defined inline below (after GcRef/GcUnref and CallableExt declarations are
  // visible) so that the hot-path Slot copy/destroy inlined at every call site
  // avoids the out-of-line call overhead measured by perf (~10% of cycles).
  inline void SlotDestroySlow();
  inline void SlotCopySlow();
  inline void SlotRetainSlow(uint64_t data);
  inline void SlotAssignSlow(uint64_t newData);
  inline void SlotMoveAssignSlow(uint64_t newData);

 public:
  // ------------ type classification (hot-path helpers) -----------------

  bool IsInt() const {
    uint64_t tag = data_ & kTopMask;
    return tag == kTagInt || tag == kTagInt64Box;
  }
  bool IsInt64Box() const { return (data_ & kTopMask) == kTagInt64Box; }
  // IEEE -inf's bit pattern (0xFFF0000000000000) falls inside the tag space;
  // it is re-encoded as the kSubNegInf sentinel and counts as a double here.
  bool IsDouble() const { return (!IsNanTagged() && !IsInt64Box()) || data_ == kNegInfSentinel; }
  bool IsFloat() const { return IsDouble() || IsInt(); }
  bool IsNanTagged() const { return (data_ & kTopMask) >= kTagHigh; }
  bool IsString() const { return Tag() == kTagString || Tag() == kTagInternedString; }
  bool IsBytes() const { return Tag() == kTagBytes; }
  bool IsObject() const { return Tag() == kTagObject; }
  bool IsIterator() const { return Tag() == kTagIterator; }
  bool IsBool() const { return Tag() == kTagMisc && SubTag() >= kSubBoolFalse && SubTag() <= kSubBoolTrue; }
  bool IsVoid() const { return Tag() == kTagMisc && SubTag() == kSubVoid; }
  bool IsFunction() const { return Tag() == kTagFunction; }
  bool IsClass() const { return Tag() == kTagClass; }
  bool IsNativeFunc() const { return Tag() == kTagNativeFunc; }
  bool IsTypeType() const { return Tag() == kTagTypeType; }
  bool IsException() const { return Tag() == kTagException; }
  bool IsPtr() const { return Tag() == kTagPtr; }
  bool IsInvalid() const { return Tag() == kTagMisc && SubTag() == kSubInvalid; }

  // Raw tag / sub-tag extraction
  uint64_t Tag() const { return data_ & kTopMask; }
  uint64_t SubTag() const { return (data_ >> kSubTagShift) & 0xF; }
  uint64_t Payload48() const { return data_ & kPtrMask; }

  // -- type query (decodes from bits; use IsXxx when possible) --

  SlotType Type() const {
    if (IsInt()) return SlotInt;  // covers kTagInt inline and kTagInt64Box
    if (IsDouble()) return SlotFloat;
    if (IsNanTagged()) {
      switch (Tag()) {
        case kTagInt:
          return SlotInt;
        case kTagMisc: {
          switch (SubTag()) {
            case kSubInvalid:
              return SlotInvalid;
            case kSubEnd:
              return SlotEnd;
            case kSubVoid:
              return SlotVoid;
            case kSubBoolFalse:
            case kSubBoolTrue:
              return SlotBool;
            case kSubOps:
              return SlotOps;
            case kSubIntrinsic:
              return SlotIntrinsic;
            case kSubNativeClass:
              return SlotNativeClass;
            default:
              return SlotInvalid;
          }
        }
        case kTagObject:
          return SlotObject;
        case kTagString:
        case kTagInternedString:
          return SlotString;
        case kTagBytes:
          return SlotBytes;
        case kTagFunction:
          return SlotFunction;
        case kTagGraph:
          return SlotGraph;
        case kTagClass:
          return SlotClass;
        case kTagNativeFunc:
          return SlotNativeFunc;
        case kTagCoro:
          return SlotCoro;
        case kTagException:
          return SlotException;
        case kTagTypeType:
          return SlotTypeType;
        case kTagPtr:
          return SlotPtr;
        case kTagTensor:
          return SlotTensor;
        case kTagIterator:
          return SlotIterator;
        default:
          return SlotInvalid;
      }
    }
    return SlotFloat;  // NaN/infinity double (not tagged)
  }

  // ---------------------- value accessors ------------------------------

  __attribute__((always_inline)) int64_t GetInt() const {
    if ((data_ & kTopMask) == kTagInt64Box) {
      // Heap-boxed full int64 (value outside the inline Int47 range).
      int64_t v;
      memcpy(&v, reinterpret_cast<GcBytes *>(data_ & kPtrMask)->data.data(), sizeof(v));
      return v;
    }
    // NOTE (NaN-boxing tag space): kTagInt64Box sits inside the IEEE-754 NaN
    // pattern range, so a float Slot whose raw bits happen to have the box
    // tag in the top 16 bits would be misread here as a heap pointer. This
    // is safe under the runtime invariant that float slots only ever hold
    // hardware-computed canonical doubles/NaNs (top-16 0x7FF8/0xFFF8, never
    // the 0xFFFD box pattern) - GetInt() must only be called on slots whose
    // type is known to be int-or-reinterpret-as-int (see InstDivLocalInt for
    // what violating that invariant cost before its runtime-type dispatch).
    return static_cast<int64_t>(data_ << 16) >> 16;
  }
  // Exact single-compare test for the inline Int47 encoding (kTagInt only -
  // excludes the heap-boxed kTagInt64Box). Hot-path gate for int-int
  // arithmetic: after this check, GetInlineInt() decodes branch-free with no
  // box test.
  __attribute__((always_inline)) bool IsInlineInt() const { return (data_ & kTopMask) == kTagInt; }
  // Branch-free inline Int47 decode. Caller must have excluded the boxed
  // encoding (e.g. via IsInlineInt).
  __attribute__((always_inline)) int64_t GetInlineInt() const { return static_cast<int64_t>(data_ << 16) >> 16; }
  double GetFloat() const {
    if (data_ == kNegInfSentinel) {
      return -std::numeric_limits<double>::infinity();
    }
    double v;
    memcpy(&v, &data_, sizeof(v));
    return v;
  }
  bool GetBool() const { return (data_ & kSubTagMask) == (kSubBoolTrue << kSubTagShift); }

  Object *GetObject() const { return reinterpret_cast<Object *>(data_ & kPtrMask); }
  GcString *GetString() const { return reinterpret_cast<GcString *>(data_ & kPtrMask); }
  GcBytes *GetBytes() const { return reinterpret_cast<GcBytes *>(data_ & kPtrMask); }
  struct Iterator *GetIterator() const { return reinterpret_cast<Iterator *>(data_ & kPtrMask); }
  CallableExt *GetCallable() const { return reinterpret_cast<CallableExt *>(data_ & kPtrMask); }
  NativeFuncExt *GetNativeFunc() const { return reinterpret_cast<NativeFuncExt *>(data_ & kPtrMask); }
  HeapFrame *GetCoro() const { return reinterpret_cast<HeapFrame *>(data_ & kPtrMask); }
  ExceptionInfo *GetException() const { return reinterpret_cast<ExceptionInfo *>(data_ & kPtrMask); }
  void *GetPtr() const { return reinterpret_cast<void *>(data_ & kPtrMask); }
  size_t GetOffset() const { return static_cast<size_t>(data_ & kPtrMask); }

  ops::Op GetOp() const { return static_cast<ops::Op>(data_ & 0xFF); }
  intrinsic::IntrinsicType GetIntrinsic() const { return static_cast<intrinsic::IntrinsicType>(data_ & 0xFF); }
  size_t GetNativeClassIndex() const { return static_cast<size_t>(data_ & kSubPayloadMask); }

  // ------------------------ GC interaction -----------------------------

  GcHeader *GcPtr() const {
    switch (Tag()) {
      case kTagObject:
      case kTagCoro:
      case kTagException:
      case kTagIterator:
        return reinterpret_cast<GcHeader *>(data_ & kPtrMask);
      case kTagString:
      case kTagInternedString:
      case kTagTypeType:
      case kTagBytes:
      case kTagInt64Box:
        return reinterpret_cast<GcHeader *>(data_ & kPtrMask);
      case kTagFunction:
      case kTagGraph:
      case kTagClass: {
        auto *c = reinterpret_cast<CallableExt *>(data_ & kPtrMask);
        if (c && c->module) return reinterpret_cast<GcHeader *>(c->module);
        return nullptr;
      }
      case kTagPtr:
      case kTagNativeFunc:
      default:
        return nullptr;
    }
  }

  // ------------------------ factory methods ----------------------------

  // NOTE: always_inline - perf showed GCC emits out-of-line calls to this in
  // BINARY_OP handlers once the range check pushes it over the default
  // inlining threshold, which costs ~2.5% cycles on integer benchmarks. The
  // box path stays noinline below so only the (well-predicted) range branch
  // is replicated at call sites.
  __attribute__((always_inline)) static Slot Int(int64_t val) {
    Slot s;
    // Inline Int47 fast path (sign bit = payload bit 47). The overwhelming
    // majority of integer values fit; the box path below is cold and kept
    // out-of-line so hot call sites (BINARY_OP etc.) do not bloat with the
    // GcNew/GcBytes code (measured ~2x on arithmetic micro-benchmarks when
    // this path was inlined).
    if (val >= kInt47Min && val <= kInt47Max) {
      s.data_ = kTagInt | (static_cast<uint64_t>(val) & kPtrMask);
      return s;
    }
    return MakeInt64Box(val);
  }
  // Full-int64 escape: box the value in a GC-managed GcBytes (8-byte
  // payload, SSO - no extra heap allocation). GcRef'd immediately so the
  // "GcBytes with refcount > 0 survive sweep" rule keeps it alive while
  // it is only held in C++ locals that GC roots cannot see. Kept noinline:
  // cold path, and inlining it into every Slot::Int call site bloats the
  // interpreter's hot arithmetic dispatch.
  __attribute__((noinline)) static Slot MakeInt64Box(int64_t val) {
    Slot s;
    char raw[8];
    memcpy(raw, &val, sizeof(raw));
    auto *gb = GcNew<GcBytes>(std::string(raw, sizeof(raw)));
    GcRef(&gb->header);
    s.data_ = kTagInt64Box | (reinterpret_cast<uint64_t>(gb) & kPtrMask);
    return s;
  }
  // Store an int result into an existing slot (arithmetic handlers).
  // Fast path: the result fits the inline Int47 range AND the old value is an
  // inline int (storeless - no GC ref to release), so data_ is rewritten
  // directly without move-assign/destructor machinery. Cold path: general
  // assignment, which boxes out-of-range results and releases any referenced
  // old value (boxed int / heap object).
  // biased = val + 2^47 fits in 48 unsigned bits exactly when val is within
  // [-2^47, 2^47-1], so the range test is a single shift.
  __attribute__((always_inline)) static void StoreInt(Slot &dst, int64_t val) {
    uint64_t biased = static_cast<uint64_t>(val) + (1ULL << 47);
    if ((biased >> 48) == 0 && (dst.data_ >> 48) == (kTagInt >> 48)) {
      dst.data_ = kTagInt | (static_cast<uint64_t>(val) & kPtrMask);
    } else {
      dst = Int(val);
    }
  }
  static Slot Float(double val) {
    Slot s;
    memcpy(&s.data_, &val, sizeof(double));
    // Normalize any NaN (including -nan) to canonical +nan. A sign-set NaN
    // (e.g. -nan = 0xFFF8...) collides with kTagException and would be
    // misclassified as a tagged slot, dereferencing a null pointer in
    // isinstance()/Type(). Canonical +nan (0x7FF8...) has top bits below
    // kTagHigh so IsNanTagged() is false and it is treated as a real double.
    if ((s.data_ & 0x7FF0000000000000ULL) == 0x7FF0000000000000ULL && (s.data_ & 0x000FFFFFFFFFFFFFULL) != 0) {
      s.data_ = 0x7FF8000000000000ULL;
    } else if (s.data_ == kTagMisc) {
      // Raw -inf bits equal the kTagMisc/kSubInvalid/0 pattern; re-encode as
      // the dedicated sentinel so it survives as a double value.
      s.data_ = kNegInfSentinel;
    }
    return s;
  }
  static Slot Bool(bool val) {
    Slot s;
    s.data_ = kTagMisc | ((val ? kSubBoolTrue : kSubBoolFalse) << kSubTagShift);
    return s;
  }
  static Slot Void() {
    Slot s;
    s.data_ = kTagMisc | (kSubVoid << kSubTagShift);
    return s;
  }
  static Slot End() {
    Slot s;
    s.data_ = kTagMisc | (kSubEnd << kSubTagShift);
    return s;
  }

  static Slot MakeObject(Object *ptr) {
    Slot s;
    if (ptr) {
      s.data_ = kTagObject | (reinterpret_cast<uint64_t>(ptr) & kPtrMask);
      GcRef(reinterpret_cast<GcHeader *>(ptr));
    }
    return s;
  }
  static Slot MakeIterator(struct Iterator *it) {
    Slot s;
    if (it) {
      s.data_ = kTagIterator | (reinterpret_cast<uint64_t>(it) & kPtrMask);
      GcRef(reinterpret_cast<GcHeader *>(it));
    }
    return s;
  }
  // Adopt raw slot bits (JIT register spill, native stack argv buffer) and
  // take the reference they imply: the raw value is a non-owning alias while
  // the reconstructed Slot's destructor runs the normal release path, so the
  // payload must be referenced here to balance it. Storeless values (inline
  // ints, doubles, interned strings, raw pointers) carry no reference and
  // are adopted as-is.
  static Slot FromRawAdoptRef(uint64_t raw) {
    Slot s;
    s.data_ = raw;
    if (!IsStorelessTag(raw & kTopMask)) {
      s.SlotCopySlow();
    }
    return s;
  }
  static Slot String(GcString *gs) {
    Slot s;
    if (gs) {
      s.data_ = kTagString | (reinterpret_cast<uint64_t>(gs) & kPtrMask);
      GcRef(reinterpret_cast<GcHeader *>(gs));
    }
    return s;
  }
  static Slot Bytes(GcBytes *gb) {
    Slot s;
    if (gb) {
      s.data_ = kTagBytes | (reinterpret_cast<uint64_t>(gb) & kPtrMask);
      GcRef(reinterpret_cast<GcHeader *>(gb));
    }
    return s;
  }
  static Slot InternedString(GcString *gs) {
    Slot s;
    if (gs) {
      s.data_ = kTagInternedString | (reinterpret_cast<uint64_t>(gs) & kPtrMask);
    }
    return s;
  }
  bool IsInternedString() const { return Tag() == kTagInternedString; }
  static Slot MakeTypeType(GcString *gs) {
    Slot s;
    if (gs) {
      s.data_ = kTagTypeType | (reinterpret_cast<uint64_t>(gs) & kPtrMask);
      GcRef(reinterpret_cast<GcHeader *>(gs));
    }
    return s;
  }
  static Slot Coro(HeapFrame *hf) {
    Slot s;
    if (hf) {
      s.data_ = kTagCoro | (reinterpret_cast<uint64_t>(hf) & kPtrMask);
      GcRef(reinterpret_cast<GcHeader *>(hf));
    }
    return s;
  }
  static Slot Exception(ExceptionInfo *info) {
    Slot s;
    if (info) {
      s.data_ = kTagException | (reinterpret_cast<uint64_t>(info) & kPtrMask);
      GcRef(reinterpret_cast<GcHeader *>(info));
    }
    return s;
  }

  static Slot MakeCallable(CallableExt *c, TagValue tag) {
    Slot s;
    if (c) s.data_ = static_cast<uint64_t>(tag) | (reinterpret_cast<uint64_t>(c) & kPtrMask);
    return s;
  }
  static Slot Function(CallableExt *c) { return MakeCallable(c, kTagFunction); }
  static Slot Graph(CallableExt *c) { return MakeCallable(c, kTagGraph); }
  static Slot Class(CallableExt *c) { return MakeCallable(c, kTagClass); }

  static Slot NativeFunc(void *func, void *api, void *data, int argCount) {
    Slot s;
    auto *nf = new NativeFuncExt{1, func, api, data, argCount};
    s.data_ = kTagNativeFunc | (reinterpret_cast<uint64_t>(nf) & kPtrMask);
    return s;
  }
  static Slot NativeFunc(void *func, void *api, void *data, int argCount, std::vector<std::string> argNames) {
    Slot s;
    auto *nf = new NativeFuncExt{1, func, api, data, argCount};
    nf->argNames = std::move(argNames);
    s.data_ = kTagNativeFunc | (reinterpret_cast<uint64_t>(nf) & kPtrMask);
    return s;
  }
  static Slot Ptr(void *ptr) {
    Slot s;
    s.data_ = kTagPtr | (reinterpret_cast<uint64_t>(ptr) & kPtrMask);
    return s;
  }
  static Slot Tensor(void *ptr) {
    Slot s;
    s.data_ = kTagTensor | (reinterpret_cast<uint64_t>(ptr) & kPtrMask);
    return s;
  }
  static Slot Ops(ops::Op op) {
    Slot s;
    s.data_ = kTagMisc | (kSubOps << kSubTagShift) | static_cast<uint64_t>(op);
    return s;
  }
  static Slot Intrinsic(intrinsic::IntrinsicType intr) {
    Slot s;
    s.data_ = kTagMisc | (kSubIntrinsic << kSubTagShift) | static_cast<uint64_t>(intr);
    return s;
  }
  static Slot NativeClass(size_t idx) {
    Slot s;
    s.data_ = kTagMisc | (kSubNativeClass << kSubTagShift) | (idx & kSubPayloadMask);
    return s;
  }
};

// ---------------------------------------------------------------------
// Inline definitions of Slot lifecycle slow paths.
//
// These are defined inline (rather than out-of-line in vm.cc) so that the
// hot-path ~Slot() / Slot(const Slot&) / operator= inlined at every call
// site can fully inline the GcRef/GcUnref calls without paying the
// out-of-line call overhead measured by perf at ~10% of total cycles.
// ---------------------------------------------------------------------

inline void Slot::SlotDestroySlow() {
  uint64_t data = data_;
  uint64_t tag = data & kTopMask;
  switch (tag) {
    case kTagObject:
    case kTagString:
    case kTagTypeType:
    case kTagCoro:
    case kTagException:
    case kTagBytes:
    case kTagInt64Box:
    case kTagIterator: {
      auto *h = reinterpret_cast<GcHeader *>(data & kPtrMask);
      if (h) {
        // Stamp the slot address so the ref-rec ring can attribute the op to
        // the exact Slot performing it (double-destroy detection).
        const bool rec = memdbg::RefRecOn();
        if (rec) {
          memdbg::SetRefSlotCtx(this);
        }
        GcUnref(h);
        if (rec) {
          memdbg::SetRefSlotCtx(nullptr);
        }
      }
      break;
    }
    case kTagFunction:
    case kTagGraph:
    case kTagClass: {
      auto *c = reinterpret_cast<CallableExt *>(data & kPtrMask);
      if (c) {
        c->release();
      }
      break;
    }
    case kTagNativeFunc: {
      auto *f = reinterpret_cast<NativeFuncExt *>(data & kPtrMask);
      if (f) {
        f->release();
      }
      break;
    }
    default:
      break;
  }
}

inline void Slot::SlotCopySlow() { SlotRetainSlow(data_); }

// Retain the resource referenced by raw slot bits without touching any slot.
// Shared by copy-construction (retain the copied value) and copy-assignment
// (retain the incoming value BEFORE the old value is released, see
// SlotAssignSlow).
inline void Slot::SlotRetainSlow(uint64_t data) {
  uint64_t tag = data & kTopMask;
  switch (tag) {
    case kTagObject:
    case kTagString:
    case kTagTypeType:
    case kTagCoro:
    case kTagException:
    case kTagBytes:
    case kTagInt64Box:
    case kTagIterator: {
      auto *h = reinterpret_cast<GcHeader *>(data & kPtrMask);
      if (h) {
        // Stamp the slot address so the ref-rec ring can attribute the op to
        // the exact Slot performing it (double-destroy detection).
        const bool rec = memdbg::RefRecOn();
        if (rec) {
          memdbg::SetRefSlotCtx(this);
        }
        GcRef(h);
        if (rec) {
          memdbg::SetRefSlotCtx(nullptr);
        }
      }
      break;
    }
    case kTagFunction:
    case kTagGraph:
    case kTagClass: {
      auto *c = reinterpret_cast<CallableExt *>(data & kPtrMask);
      if (c) {
        c->retain();
      }
      break;
    }
    case kTagNativeFunc: {
      auto *f = reinterpret_cast<NativeFuncExt *>(data & kPtrMask);
      if (f) {
        f->retain();
      }
      break;
    }
    default:
      break;
  }
}

inline void Slot::SlotAssignSlow(uint64_t newData) {
  // Retain the incoming value BEFORE releasing the current one. newData may
  // alias into the resource graph of the value this slot holds: InstLoadAttr
  // replaces the stack's receiver slot with a slot read from the receiver's
  // own flatAttrs/attrs storage, so destroy-first would free that storage and
  // then retain dangling bits (use-after-free, order-dependent corruption).
  // Retain-first performs the same two ref ops in the safe order with no
  // window where the incoming value is unowned.
  const uint64_t newTag = newData & kTopMask;
  if (!IsStorelessTag(newTag)) {
    SlotRetainSlow(newData);
  }
  const uint64_t oldTag = data_ & kTopMask;
  if (!IsStorelessTag(oldTag)) {
    SlotDestroySlow();
  }
  data_ = newData;
}

inline void Slot::SlotMoveAssignSlow(uint64_t newData) {
  uint64_t oldTag = data_ & kTopMask;
  if (!IsStorelessTag(oldTag)) {
    SlotDestroySlow();
  }
  data_ = newData;
}
struct SlotHash {
  size_t operator()(const Slot &s) const noexcept {
    if (s.IsDouble()) {
      // Value-equal doubles must hash equal: -0.0 == 0.0 per SlotEqual, so
      // the bit hash must not split them (a set would lose contains() and
      // remove() whenever the probe chain separated the two zeros).
      double d = s.GetFloat();
      if (d == 0.0) {
        d = 0.0;
      }
      return std::hash<double>{}(d);
    }
    if (s.IsInt()) {
      return std::hash<int64_t>{}(s.GetInt());
    }
    if (s.Type() == SlotString || s.Type() == SlotTypeType) {
      GcString *gs = s.GetString();
      if (gs != nullptr) {
        return std::hash<std::string_view>{}(std::string_view(gs->data.data(), gs->data.size()));
      }
      return std::hash<const void *>{}(gs);
    }
    if (s.Type() == SlotBytes) {
      GcBytes *gb = s.GetBytes();
      if (gb != nullptr) {
        return std::hash<std::string_view>{}(std::string_view(gb->data.data(), gb->data.size()));
      }
      return std::hash<const void *>{}(gb);
    }
    return std::hash<uint64_t>{}(s.data_);
  }
};

struct SlotEqual {
  bool operator()(const Slot &lhs, const Slot &rhs) const noexcept {
    if (lhs.data_ == rhs.data_) {
      return true;
    }
    if (lhs.IsDouble() && rhs.IsDouble()) {
      return lhs.GetFloat() == rhs.GetFloat();
    }
    if (lhs.IsInt() && rhs.IsInt()) {
      // Covers mixed inline-Int47 / heap-boxed encodings of the same value
      // (two boxes of the same value are distinct allocations).
      return lhs.GetInt() == rhs.GetInt();
    }
    if (lhs.Type() != rhs.Type()) {
      return false;
    }
    if (lhs.Type() == SlotString || lhs.Type() == SlotTypeType) {
      GcString *a = lhs.GetString();
      GcString *b = rhs.GetString();
      if (a == nullptr && b == nullptr) {
        return true;
      }
      if (a == nullptr || b == nullptr) {
        return false;
      }
      // Same immutable object across the owned/interned slot encodings:
      // one pointer test instead of a content compare.
      if (a == b) {
        return true;
      }
      return a->data == b->data;
    }
    if (lhs.Type() == SlotBytes) {
      GcBytes *a = lhs.GetBytes();
      GcBytes *b = rhs.GetBytes();
      if (a == nullptr && b == nullptr) {
        return true;
      }
      if (a == nullptr || b == nullptr) {
        return false;
      }
      return a->data == b->data;
    }
    return false;
  }
};

// Free comparison operators for Slot values (the COMPARE_OP macro in vm.h
// generates the bodies in core/ops/arith_compare.cc). The fused
// compare-jump superinstructions expand to these operators.
bool operator==(const Slot &lhs, const Slot &rhs);
bool operator!=(const Slot &lhs, const Slot &rhs);
bool operator>(const Slot &lhs, const Slot &rhs);
bool operator<(const Slot &lhs, const Slot &rhs);
bool operator>=(const Slot &lhs, const Slot &rhs);
bool operator<=(const Slot &lhs, const Slot &rhs);

using Argument = Slot;  // Argument is also a Slot.
using Result = Slot;    // Result is also a Slot.
// ---------------------------------------------------------------------
// SlotStack - high-performance replacement for std::vector<Slot>
// as the VM operand stack.
//
// Design goals:
//   * Drop-in replacement for std::vector<Slot> at all current call
//     sites in vm.cc, but with PascalCase method names matching the
//     project's naming convention (see FlatHashMap).
//   * Eliminate the libstdc++ call overhead that perf showed at
//     ~16% of cycles on list_append_pop (9.4% destroy + 7.2% emplace_back).
//     All hot-path methods are `__attribute__((always_inline))` so the
//     dispatcher can fold them into the dispatch loop.
//   * Keep the GC contract: every Slot placed into the stack is owned
//     (GcRef on push, GcUnref on pop / destroy). GC's `GcMarkRoots`
//     walks the stack via begin()/end() and traces every Slot.
//   * Frame reuse: `Clear()` keeps the buffer for the next frame use
//     (matches the previous vector behaviour where `clear` did not
//     shrink capacity).
//
// Hard requirements (verified by static audit of vm.cc):
//   1. Contiguous storage - `Data()` is used as `Slot*` with pointer
//      arithmetic for SlotArgsView argument passing.
//   2. Random-access reverse iterator - `*(Rbegin()+N)` is used.
//   3. Element-reference stability across `PopBack` (no invalidation
//      of other elements).
//   4. Default-constructible + move-constructible + move-assignable
//      (Frame is stored inside std::vector<Frame>).
// ---------------------------------------------------------------------
class SlotStack {
 public:
  using value_type = Slot;
  using size_type = size_t;
  using difference_type = ptrdiff_t;
  using reference = Slot &;
  using const_reference = const Slot &;
  using pointer = Slot *;
  using const_pointer = const Slot *;
  using iterator = Slot *;
  using const_iterator = const Slot *;
  using reverse_iterator = std::reverse_iterator<Slot *>;
  using const_reverse_iterator = std::reverse_iterator<const Slot *>;

 private:
  static constexpr size_t kInlineCap = 8;
  Slot inline_[kInlineCap];
  Slot *buf_{inline_};
  size_t size_{0};
  size_t cap_{kInlineCap};

  // Destroy [begin, end) in place. Called whenever we shrink the live
  // range so owned Slots have their ref counts decremented.
  inline void DestroyRange(size_t begin, size_t end) noexcept {
    for (size_t i = begin; i < end; ++i) {
      buf_[i].~Slot();
      buf_[i].data_ = Slot::kTagMisc;
    }
  }

  // Grow to newCap (>= size+1), preserving existing elements via move.
  // Slot's move ctor is noexcept and does not touch ref counts.
  void Grow(size_t newCap) {
    if (newCap < kInlineCap * 2) {
      newCap = kInlineCap * 2;
    }
    Slot *newBuf = static_cast<Slot *>(::operator new(newCap * sizeof(Slot)));
    for (size_t i = 0; i < size_; ++i) {
      new (&newBuf[i]) Slot(std::move(buf_[i]));
    }
    DestroyRange(0, size_);
    if (buf_ != inline_) {
      ::operator delete(buf_);
    }
    buf_ = newBuf;
    cap_ = newCap;
  }

  // Slow path for EmplaceBack when the buffer is full. Splitting it out
  // keeps the fast path small enough to be inlined into the dispatch loop.
  template <class... Args>
  Slot &EmplaceBackSlow(Args &&...args) {
    Grow(cap_ * 2);
    new (&buf_[size_]) Slot(std::forward<Args>(args)...);
    return buf_[size_++];
  }

 public:
  SlotStack() : buf_(inline_), cap_(kInlineCap) {}
  ~SlotStack() {
    // Slots beyond size_ may contain stale data left by buffer memory reuse.
    // The inlined/O3-optimized destructor clears the whole inline array based
    // on the slot tag without honoring size_, so force them to kTagMisc first
    // to ensure a stale managed reference is never released a second time.
    for (size_t i = size_; i < kInlineCap; ++i) {
      inline_[i].data_ = Slot::kTagMisc;
    }
    DestroyRange(0, size_);
    if (buf_ != inline_) {
      ::operator delete(buf_);
    }
  }

  SlotStack(const SlotStack &) = delete;
  SlotStack &operator=(const SlotStack &) = delete;

  SlotStack(SlotStack &&o) noexcept {
    if (o.buf_ == o.inline_) {
      buf_ = inline_;
      cap_ = kInlineCap;
      for (size_t i = 0; i < o.size_; ++i) {
        new (&inline_[i]) Slot(std::move(o.inline_[i]));
        o.inline_[i].~Slot();
      }
      size_ = o.size_;
      o.size_ = 0;
    } else {
      buf_ = o.buf_;
      size_ = o.size_;
      cap_ = o.cap_;
      o.buf_ = o.inline_;
      o.size_ = 0;
      o.cap_ = kInlineCap;
    }
  }

  SlotStack &operator=(SlotStack &&o) noexcept {
    if (this != &o) {
      DestroyRange(0, size_);
      if (buf_ != inline_) {
        ::operator delete(buf_);
      }
      if (o.buf_ == o.inline_) {
        buf_ = inline_;
        cap_ = kInlineCap;
        for (size_t i = 0; i < o.size_; ++i) {
          new (&inline_[i]) Slot(std::move(o.inline_[i]));
          o.inline_[i].~Slot();
        }
        size_ = o.size_;
        o.size_ = 0;
      } else {
        buf_ = o.buf_;
        size_ = o.size_;
        cap_ = o.cap_;
        o.buf_ = o.inline_;
        o.size_ = 0;
        o.cap_ = kInlineCap;
      }
    }
    return *this;
  }

  // -- Capacity -----------------------------------------------------
  size_t Size() const noexcept { return size_; }
  bool Empty() const noexcept { return size_ == 0; }
  size_t Capacity() const noexcept { return cap_; }

  // -- Element access -----------------------------------------------
  Slot &operator[](size_t i) { return buf_[i]; }
  const Slot &operator[](size_t i) const { return buf_[i]; }
  Slot &Back() { return buf_[size_ - 1]; }
  const Slot &Back() const { return buf_[size_ - 1]; }
  Slot *Data() noexcept { return buf_; }
  const Slot *Data() const noexcept { return buf_; }

  // -- Iterators ----------------------------------------------------
  iterator begin() noexcept { return buf_; }
  iterator end() noexcept { return buf_ + size_; }
  const_iterator begin() const noexcept { return buf_; }
  const_iterator end() const noexcept { return buf_ + size_; }
  const_iterator cbegin() const noexcept { return buf_; }
  const_iterator cend() const noexcept { return buf_ + size_; }
  reverse_iterator rbegin() noexcept { return reverse_iterator(end()); }
  const_reverse_iterator crbegin() const noexcept { return const_reverse_iterator(end()); }
  const_reverse_iterator rbegin() const noexcept { return const_reverse_iterator(end()); }
  reverse_iterator rend() noexcept { return reverse_iterator(begin()); }
  const_reverse_iterator crend() const noexcept { return const_reverse_iterator(begin()); }
  const_reverse_iterator rend() const noexcept { return const_reverse_iterator(begin()); }

  // -- Modifiers ----------------------------------------------------
  // PushBack: by-value (matches std::vector's two overloads in spirit;
  // rvalue is moved into place, lvalue is copy-constructed then moved).
  __attribute__((always_inline)) void PushBack(Slot s) {
    if (__builtin_expect(size_ < cap_, 1)) {
      new (&buf_[size_]) Slot(std::move(s));
      ++size_;
    } else {
      Grow(cap_ * 2);
      new (&buf_[size_]) Slot(std::move(s));
      ++size_;
    }
  }

  template <class... Args>
  __attribute__((always_inline)) Slot &EmplaceBack(Args &&...args) {
    if (__builtin_expect(size_ < cap_, 1)) {
      new (&buf_[size_]) Slot(std::forward<Args>(args)...);
      return buf_[size_++];
    }
    return EmplaceBackSlow(std::forward<Args>(args)...);
  }

  __attribute__((always_inline)) void PopBack() {
    if (__builtin_expect(size_ > 0, 1)) {
      --size_;
      buf_[size_].~Slot();
      buf_[size_].data_ = Slot::kTagMisc;
    }
  }

  // Clear: destroy all live elements, keep the buffer for reuse.
  void Clear() noexcept {
    DestroyRange(0, size_);
    size_ = 0;
  }

  // Resize: matches std::vector semantics. Used in the codebase only to
  // truncate (drop top N args in bulk) - but the general form is kept
  // for safety.
  void Resize(size_t newSize) {
    if (newSize < size_) {
      DestroyRange(newSize, size_);
      size_ = newSize;
    } else if (newSize > size_) {
      if (newSize > cap_) {
        Grow(newSize);
      }
      for (size_t i = size_; i < newSize; ++i) {
        new (&buf_[i]) Slot();
      }
      size_ = newSize;
    }
  }

  // Erase [first, last): destroy removed range, shift [last, end) down.
  iterator Erase(const_iterator first, const_iterator last) {
    size_t startIdx = static_cast<size_t>(first - buf_);
    size_t endIdx = static_cast<size_t>(last - buf_);
    if (startIdx >= endIdx) {
      return buf_ + startIdx;
    }
    if (endIdx > size_) {
      endIdx = size_;
    }
    DestroyRange(startIdx, endIdx);
    size_t moveCount = size_ - endIdx;
    for (size_t i = 0; i < moveCount; ++i) {
      new (&buf_[startIdx + i]) Slot(std::move(buf_[endIdx + i]));
      buf_[endIdx + i].~Slot();
    }
    size_ -= (endIdx - startIdx);
    return buf_ + startIdx;
  }

  iterator Erase(const_iterator pos) { return Erase(pos, pos + 1); }

  // Insert at pos: shifts [pos, end) up by one, places val at pos.
  iterator Insert(const_iterator pos, Slot &&val) {
    size_t idx = static_cast<size_t>(pos - buf_);
    if (idx > size_) {
      idx = size_;
    }
    if (size_ >= cap_) {
      // Reallocation path: build a new buffer with the hole at idx.
      size_t newCap = cap_ * 2;
      Slot *newBuf = static_cast<Slot *>(::operator new(newCap * sizeof(Slot)));
      for (size_t i = 0; i < idx; ++i) {
        new (&newBuf[i]) Slot(std::move(buf_[i]));
      }
      new (&newBuf[idx]) Slot(std::move(val));
      for (size_t i = idx; i < size_; ++i) {
        new (&newBuf[i + 1]) Slot(std::move(buf_[i]));
      }
      DestroyRange(0, size_);
      if (buf_ != inline_) {
        ::operator delete(buf_);
      }
      buf_ = newBuf;
      cap_ = newCap;
      ++size_;
      return buf_ + idx;
    }
    // In-place path: shift up.
    if (size_ > idx) {
      new (&buf_[size_]) Slot(std::move(buf_[size_ - 1]));
      for (size_t i = size_ - 1; i > idx; --i) {
        new (&buf_[i]) Slot(std::move(buf_[i - 1]));
      }
      buf_[idx].~Slot();
      buf_[idx].data_ = Slot::kTagMisc;
    }
    new (&buf_[idx]) Slot(std::move(val));
    ++size_;
    return buf_ + idx;
  }
};

static_assert(sizeof(SlotStack) >= sizeof(Slot *) + 2 * sizeof(size_t) + 8 * sizeof(Slot),
              "SlotStack should be pointer + sizes + inline buffer");

}  // namespace vm
}  // namespace lang
#endif  // __VM_SLOT_H__
