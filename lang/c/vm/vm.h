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

#ifndef __VM_VM_H__
#define __VM_VM_H__

#include <deque>
#include <dlfcn.h>
#include <iomanip>
#include <limits>
#include <memory>
#include <set>
#include <unordered_map>
#include <unordered_set>

#include <cstdio>
#include <functional>

#include "event_loop.h"
#include "api/lang_module.h"
#include "native/native_class.h"
#include "compiler/compiler.h"
#include "compiler/cache/bytecode_cache.h"
#include "ops/ops_name.h"
#include "runtime/executor.h"
#include "vm/intrinsic.h"

#include "vm/gc.h"
#include "vm/flat_hash_map.h"

namespace lang {
namespace jit {
struct Trace;
class TraceRecorder;
}  // namespace jit

namespace vm {
using namespace compiler;

struct Upvalue;
class UpvaluePool;
struct Frame;
struct HeapFrame;

// Module API population (defined in module_api.cc)
void PopulateModuleApi(LangModuleApi *api, VM *vm, Object *namespaceObj);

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

  SlotEnd
};

struct ExceptionInfo;  // Forward declaration (defined below)

// Heap-allocated extension for SlotFunction/Graph/Class.
// NOT GC-managed — uses manual refcounting.
struct CallableExt {
  int refcount{1};
  ssize_t codeIndex;     // Index into codes_ (was value.offset)
  Object *module;        // Defining module (was ext.funcExt_.module_)
  Upvalue **upvalues;    // Closure upvalues (was ext.funcExt_.upvalues_)

  void retain() { ++refcount; }
  void release() { if (--refcount == 0) delete this; }
};

// Heap-allocated extension for SlotNativeFunc.
// NOT GC-managed — uses manual refcounting.
struct NativeFuncExt {
  int refcount{1};
  void *func;            // Native C function pointer (was value.addr)
  void *api;             // LangModuleApi* (was ext.nativeExt_.api_)
  int argCount;          // (was ext.nativeExt_.argCount_)

  void retain() { ++refcount; }
  void release() { if (--refcount == 0) delete this; }
};

struct Slot {
  SlotType type;
  union {
    void *addr;                           // SlotObject, SlotCoro, SlotException, SlotPtr, SlotTensor
    size_t offset;                        // SlotNativeClass (native class index)
    bool bool_;                           // SlotBool
    ssize_t int_;                         // SlotInt
    double float_;                        // SlotFloat
    GcString *gcStr;                      // SlotString, SlotTypeType (was ext.gcStr_)
    CallableExt *callable;                // SlotFunction, SlotGraph, SlotClass
    NativeFuncExt *nativeFunc;            // SlotNativeFunc
    ops::Op op;                           // SlotOps
    intrinsic::IntrinsicType intr;        // SlotIntrinsic
  } value;

  // Lifecycle management
  Slot() : type(SlotInvalid) {
    memset(&value, 0, sizeof(value));
  }

  ~Slot() {
    if (auto *h = GcPtr()) {
      GcUnref(h);
    }
    if (type == SlotFunction || type == SlotGraph || type == SlotClass) {
      if (value.callable != nullptr) value.callable->release();
    } else if (type == SlotNativeFunc) {
      if (value.nativeFunc != nullptr) value.nativeFunc->release();
    }
  }

  Slot(const Slot &other) : type(other.type), value(other.value) {
    if (type == SlotFunction || type == SlotGraph || type == SlotClass) {
      if (value.callable != nullptr) value.callable->retain();
    } else if (type == SlotNativeFunc) {
      if (value.nativeFunc != nullptr) value.nativeFunc->retain();
    }
    if (auto *h = GcPtr()) {
      GcRef(h);
    }
  }

  Slot(Slot &&other) noexcept : type(other.type), value(other.value) {
    other.type = SlotInvalid;
    other.value.addr = nullptr;
  }

  Slot &operator=(const Slot &other) {
    if (this == &other) {
      return *this;
    }
    this->~Slot();
    new (this) Slot(other);
    return *this;
  }

  Slot &operator=(Slot &&other) noexcept {
    if (this == &other) {
      return *this;
    }
    this->~Slot();
    new (this) Slot(std::move(other));
    return *this;
  }

  // Return GcHeader* if this Slot holds a GC-managed object, nullptr otherwise
  GcHeader *GcPtr() const {
    switch (type) {
      case SlotObject:
      case SlotCoro:
      case SlotException:
        return reinterpret_cast<GcHeader *>(value.addr);
      case SlotString:
      case SlotTypeType:
        return reinterpret_cast<GcHeader *>(value.gcStr);
      case SlotFunction:
      case SlotGraph:
      case SlotClass:
        if (value.callable != nullptr && value.callable->module != nullptr) {
          return reinterpret_cast<GcHeader *>(value.callable->module);
        }
        return nullptr;
      case SlotPtr:
      case SlotNativeFunc:
        return nullptr;
      default:
        return nullptr;
    }
  }

  // Factory for GC-managed Object
  static Slot WrapObject(Object *obj) {
    Slot s;
    if (obj != nullptr) {
      s.type = SlotObject;
      s.value.addr = obj;
      GcRef(reinterpret_cast<GcHeader *>(obj));
    }
    return s;
  }

  // Factory for GC-managed GcString (SlotString)
  static Slot WrapString(GcString *gs) {
    Slot s;
    if (gs != nullptr) {
      s.type = SlotString;
      s.value.gcStr = gs;
      GcRef(reinterpret_cast<GcHeader *>(gs));
    }
    return s;
  }

  // Make a type descriptor slot (SlotTypeType) from a GC-managed GcString
  static Slot MakeTypeType(GcString *gs) {
    Slot s;
    if (gs != nullptr) {
      s.type = SlotTypeType;
      s.value.gcStr = gs;
      GcRef(reinterpret_cast<GcHeader *>(gs));
    }
    return s;
  }

  // Factory for coroutine handle (SlotCoro)
  static Slot WrapCoro(HeapFrame *hf) {
    Slot s;
    if (hf != nullptr) {
      s.type = SlotCoro;
      s.value.addr = hf;
      GcRef(reinterpret_cast<GcHeader *>(hf));
    }
    return s;
  }

  // Factory for exception info (SlotException)
  static Slot WrapException(ExceptionInfo *info) {
    Slot s;
    if (info != nullptr) {
      s.type = SlotException;
      s.value.addr = info;
      GcRef(reinterpret_cast<GcHeader *>(info));
    }
    return s;
  }

  // Factory for native C function (SlotNativeFunc)
  static Slot WrapNativeFunc(void *func, void *api, int argCount) {
    Slot s;
    s.type = SlotNativeFunc;
    s.value.nativeFunc = new NativeFuncExt{1, func, api, argCount};
    return s;
  }

  // Factory for opaque pointer (SlotPtr) — stores a raw void* without GC management.
  static Slot WrapPtr(void *ptr) {
    Slot s;
    s.type = SlotPtr;
    s.value.addr = ptr;
    return s;
  }
};

// ========== Coroutine types ==========

enum CoroState {
  CORO_READY,      // Runnable — waiting to be scheduled (newly created or resumed after yield)
  CORO_RUNNING,    // Currently executing instructions (set by RunCoroSlice, cleared on yield)
  CORO_SUSPENDED,  // Cooperative yield — paused via `co yield` or intrinsic yield, resumes on next scheduler tick
  CORO_WAITING,    // I/O blocked — waiting for external event (CoroBlock), resumes via CoroUnblock callback
  CORO_DONE        // Finished execution — result available, awaiting cleanup
};

// Exception base class — used for user-thrown values (throw expr)
class Exception : public std::exception {
  std::string message_;
  Slot value_;
  ssize_t lineno_;
  int colStart_;
  int colLen_;
  std::string filename_;

 public:
  Exception(const std::string &msg, ssize_t lineno, int colStart = 0, int colLen = 1)
      : message_(msg), lineno_(lineno), colStart_(colStart), colLen_(colLen) {
    value_.type = SlotVoid;
  }
  Exception(const std::string &msg, ssize_t lineno, int colStart, int colLen, const Slot &val)
      : message_(msg), value_(val), lineno_(lineno), colStart_(colStart), colLen_(colLen) {}
  const char *what() const noexcept override { return message_.c_str(); }
  const Slot &value() const noexcept { return value_; }
  ssize_t lineno() const noexcept { return lineno_; }
  int colStart() const noexcept { return colStart_; }
  int colLen() const noexcept { return colLen_; }
  const std::string &filename() const noexcept { return filename_; }
  void setFilename(const std::string &f) { filename_ = f; }
  virtual bool isRuntimeError() const noexcept { return false; }
};

// RuntimeError — VM runtime errors (type mismatch, div by zero, etc.)
class RuntimeError : public Exception {
 public:
  RuntimeError(const std::string &msg, const std::string &filename, ssize_t lineno, int colStart, int colLen)
      : Exception(msg, lineno, colStart, colLen) {
    if (!filename.empty()) {
      setFilename(filename);
    }
  }
  bool isRuntimeError() const noexcept override { return true; }
};

struct ExceptionHandler {
  ssize_t catchPc;        // PC for catch/finally landing pad
  ssize_t catchVarIndex;  // Symbol index for catch variable (-1 = bare catch, -2 = finally handler)
  size_t stackDepth;      // Stack depth to restore on unwinding
  size_t frameDepth;      // Frame depth to restore on unwinding
  bool isFinally{false};  // True if this is a finally handler (catchVarIndex == -2)
};

struct SlotHash {
  size_t operator()(const Slot &s) const noexcept {
    size_t h = static_cast<size_t>(s.type);
    switch (s.type) {
      case SlotBool:
        h ^= std::hash<bool>{}(s.value.bool_);
        break;
      case SlotInt:
        h ^= std::hash<ssize_t>{}(s.value.int_);
        break;
      case SlotFloat:
        h ^= std::hash<double>{}(s.value.float_);
        break;
      case SlotString:
      case SlotTypeType:
        if (s.value.gcStr != nullptr) {
          h ^= std::hash<std::string>{}(s.value.gcStr->data);
        } else {
          h ^= std::hash<const void *>{}(s.value.gcStr);
        }
        break;
      case SlotObject:
        h ^= std::hash<const void *>{}(s.value.addr);
        break;
      case SlotCoro:
        h ^= std::hash<const void *>{}(s.value.addr);
        break;
      case SlotException:
        h ^= std::hash<const void *>{}(s.value.addr);
        break;
      case SlotNativeFunc:
        h ^= std::hash<const void *>{}(s.value.nativeFunc);
        break;
      case SlotPtr:
        h ^= std::hash<const void *>{}(s.value.addr);
        break;
      case SlotNativeClass:
        h ^= std::hash<size_t>{}(s.value.offset);
        break;
      default:
        break;
    }
    return h;
  }
};

struct SlotEqual {
  bool operator()(const Slot &lhs, const Slot &rhs) const noexcept {
    if (lhs.type != rhs.type) {
      return false;
    }
    switch (lhs.type) {
      case SlotVoid:
        return true;
      case SlotBool:
        return lhs.value.bool_ == rhs.value.bool_;
      case SlotInt:
        return lhs.value.int_ == rhs.value.int_;
      case SlotFloat:
        return lhs.value.float_ == rhs.value.float_;
      case SlotString:
      case SlotTypeType:
        if (lhs.value.gcStr == nullptr && rhs.value.gcStr == nullptr) {
          return true;
        }
        if (lhs.value.gcStr == nullptr || rhs.value.gcStr == nullptr) {
          return false;
        }
        return lhs.value.gcStr->data == rhs.value.gcStr->data;
      case SlotObject:
        return lhs.value.addr == rhs.value.addr;
      case SlotCoro:
        return lhs.value.addr == rhs.value.addr;
      case SlotException:
        return lhs.value.addr == rhs.value.addr;
      case SlotNativeFunc:
        return lhs.value.nativeFunc == rhs.value.nativeFunc;
      case SlotPtr:
        return lhs.value.addr == rhs.value.addr;
      case SlotNativeClass:
        return lhs.value.offset == rhs.value.offset;
      default:
        return false;
    }
  }
};

struct Array {
  GcHeader header;  // GC header (MUST be first field)
  std::vector<Slot> elements;
};

// Dict: hash table storage with heterogeneous Slot keys (preserves type)
struct Dict {
  GcHeader header;  // GC header (MUST be first field)
  std::unordered_map<Slot, Slot, SlotHash, SlotEqual> entries;
};

// Set: hash set with heterogeneous Slot members (preserves type)
struct Set {
  GcHeader header;  // GC header (MUST be first field)
  std::unordered_set<Slot, SlotHash, SlotEqual> members;
};

// Object instance: stores attributes and reference to class definition
struct WaitGroupData {
  int counter{0};
  std::vector<HeapFrame *> waiters;
};

struct Object {
  GcHeader header;                              // GC header (MUST be first field)
  std::string className;                        // Class name
  Uint32FlatMap<Slot> attrs;                    // Object attributes (interned name IDs, fast flat hash map)
  size_t classCodeIndex;                        // Index to class definition in codes_
  Array *arrayData{nullptr};                    // Optional array data for list objects
  Dict *dictData{nullptr};                      // Optional dict data for dict objects
  Set *setData{nullptr};                        // Optional set data for set objects
  WaitGroupData *waitData{nullptr};             // Optional waitGroup data
  std::vector<Slot> flatAttrs;
};

using Argument = Slot;  // Argument is also a Slot.
using Result = Slot;    // Result is also a Slot.

struct Upvalue {
  Slot *stackPtr;  // Points to frame slot while frame is alive (open)
  Slot heapValue;  // Value copy after frame is destroyed (closed)
  bool isClosed;   // true after frame owning the variable is destroyed
  Upvalue *next;   // Linked list for openUpvalues_ management
};

class UpvaluePool {
 public:
  Upvalue *NewUpvalue() {
    auto uv = std::make_unique<Upvalue>();
    Upvalue *ptr = uv.get();
    individualUpvalues_.emplace_back(std::move(uv));
    return ptr;
  }
  Upvalue **NewUpvaluePtrArray(size_t count) {
    auto arr = std::make_unique<Upvalue *[]>(count);
    Upvalue **ptr = arr.get();
    upvaluePtrArrays_.emplace_back(std::move(arr));
    return ptr;
  }
  void Clear() {
    individualUpvalues_.clear();
    upvaluePtrArrays_.clear();
  }

 private:
  std::vector<std::unique_ptr<Upvalue>> individualUpvalues_;
  std::vector<std::unique_ptr<Upvalue *[]>> upvaluePtrArrays_;
};

struct Frame {
  CodeType type;
  size_t code;
  size_t pc{0};
  std::vector<Slot> slots;                               // Slot stack.
  std::vector<Slot> vars;                                // Variables by offset.
  std::unordered_map<std::string, Slot> names;           // Name map.
  std::unordered_map<std::string, ssize_t> symbolIndex;  // O(1) symbol lookup (instead of linear scan)
  Upvalue **upvalues{nullptr};                           // Upvalue pointer array for closure variables
  Object *moduleObject{nullptr};
  bool returnModuleToCaller{false};
  bool cacheModule{false};
  std::unordered_map<std::string, Slot> initializerOverrides;
  std::unordered_set<std::string> usedInitializerOverrides;
  const InstCall *instsBase{nullptr};  // Cached codes_[code].insts.data() for fast AnchorIP
  size_t instsCount{0};                // Cached codes_[code].insts.size()
  size_t numVars{0};                   // Cached codes_[code].symbols.size()
  size_t numArgs{0};                   // Cached codes_[code].argNames.size()
  std::vector<size_t> returnStack;     // Saved PCs for self-recursive call/return (paired with savedVars)
  std::vector<Slot> savedVars;         // Saved vars to restore on self-recursive return
};

struct HeapFrame : public GcHeader {
  CoroState state{CORO_READY};
  std::vector<Frame> stack;  // Complete call stack for this coroutine
  size_t stackDepth{0};      // Current frame depth into stack
  size_t retryPc{0};         // For I/O retry (Phase 2)
  Slot result;
  void *coroNativeContext{nullptr};                 // Saved native function context for I/O resume
  bool coroResumingNative{false};                   // True when re-dispatching yielded native instruction
  std::vector<ExceptionHandler> exceptionHandlers;  // Persisted across coroutine slices
  HeapFrame() { refcount = 0; }
  ~HeapFrame() = default;
};

template <>
struct GcTypeFor<lang::vm::HeapFrame> {
  static constexpr GcType value = GcType_HeapFrame;
};

// Exception info: stores caught exception metadata for SlotException slots.
struct ExceptionInfo {
  GcHeader header;
  std::string filename;
  std::string message;
  ssize_t lineno;
  int colStart;
  int colLen;
};

template <>
struct GcTypeFor<lang::vm::ExceptionInfo> {
  static constexpr GcType value = GcType_ExceptionInfo;
};

inline const char *GetSlotTypeStr(const Slot &slot) {
  switch (slot.type) {
    case SlotBool: {
      return "bool";
    }
    case SlotInt: {
      return "int";
    }
    case SlotFloat: {
      return "float";
    }
    case SlotString: {
      return "str";
    }
    case SlotFunction: {
      return "function";
    }
    case SlotGraph: {
      return "graph";
    }
    case SlotClass: {
      return "class";
    }
    case SlotNativeClass: {
      return "class";
    }
    case SlotModule: {
      return "module";
    }
    case SlotObject: {
      return "object";
    }
    case SlotVoid: {
      return "void";
    }
    case SlotTensor: {
      return "tensor";
    }
    case SlotOps: {
      return "ops";
    }
    case SlotIntrinsic: {
      return "intrinsic";
    }
    case SlotTypeType: {
      return "type";
    }
    case SlotCoro: {
      return "coro";
    }
    case SlotPtr: {
      return "ptr";
    }
    case SlotNativeFunc: {
      return "native";
    }
    case SlotException: {
      return "exception";
    }
    case SlotInvalid: {
      return "<invalid>";
    }
    default:
      // unknown
      return "<unknown>";
  }
}

// Convert type name string to SlotType for type checking
inline SlotType GetSlotTypeFromName(const std::string &typeName) {
  if (typeName == "int" || typeName == "Int") {
    return SlotInt;
  } else if (typeName == "float" || typeName == "Float") {
    return SlotFloat;
  } else if (typeName == "bool" || typeName == "Bool") {
    return SlotBool;
  } else if (typeName == "string" || typeName == "String" || typeName == "str") {
    return SlotString;
  } else if (typeName == "list") {
    return SlotObject;  // list is stored as Object with arrayData
  } else if (typeName == "set") {
    return SlotObject;  // set is stored as Object with setData
  } else if (typeName == "dict") {
    return SlotObject;  // dict is stored as Object with dictData
  } else if (typeName == "tensor" || typeName == "Tensor") {
    return SlotTensor;
  } else if (typeName == "void" || typeName == "Void") {
    return SlotVoid;
  }
  return SlotInvalid;  // Unknown type
}

void AppendSlotStrRecursive(const Slot &slot, std::string &result, int depth = 0);

inline void GetSlotStr(const Slot &slot, std::stringstream &ss) {
  switch (slot.type) {
    case SlotBool: {
      ss << (slot.value.bool_ ? "true" : "false");
      break;
    }
    case SlotInt: {
      ss << std::to_string(slot.value.int_);
      break;
    }
    case SlotFloat: {
      ss << std::setprecision(std::numeric_limits<double>::max_digits10) << slot.value.float_;
      break;
    }
    case SlotString: {
      ss << slot.value.gcStr->data;
      break;
    }
    case SlotObject: {
      std::string tmp;
      AppendSlotStrRecursive(slot, tmp, 0);
      ss << tmp;
      break;
    }
    case SlotFunction: {
      ss << "function:" << slot.value.callable;
      break;
    }
    case SlotGraph: {
      ss << "graph:" << slot.value.callable;
      break;
    }
    case SlotClass: {
      ss << "class:" << slot.value.callable;
      break;
    }
    case SlotNativeClass: {
      ss << "native:" << slot.value.offset;
      break;
    }
    case SlotModule: {
      ss << "module:" << slot.value.offset;
      break;
    }
    case SlotVoid: {
      ss << "void";
      break;
    }
    case SlotTensor: {
      ss << "tensor:" << slot.value.addr;
      break;
    }
    case SlotOps: {
      ss << "ops:" << ops::ToStr(slot.value.op);
      break;
    }
    case SlotIntrinsic: {
      ss << "intrinsic:" << slot.value.addr;
      break;
    }
    case SlotTypeType: {
      ss << slot.value.gcStr->data;
      break;
    }
    case SlotPtr: {
      ss << "<ptr:" << slot.value.addr << ">";
      break;
    }
    case SlotException: {
      auto *ex = static_cast<ExceptionInfo *>(slot.value.addr);
      if (ex != nullptr) {
        ss << ex->filename << ":" << ex->lineno << ":" << ex->colStart << ": " << ex->message;
      } else {
        ss << "<null exception>";
      }
      break;
    }
    case SlotInvalid: {
      ss << "<invalid>";
      break;
    }
    default:
      // unknown
      ss << "<unknown>(" << slot.type << ")";
  }
}

inline std::string ToString(const Slot &slot) {
  std::stringstream ss;
  GetSlotStr(slot, ss);
  return ss.str();
}

// Fast string helpers for concatenation (avoid stringstream overhead)
inline size_t GetSlotStrLen(const Slot &slot) {
  switch (slot.type) {
    case SlotBool:
      return (slot.value.bool_ ? 4 : 5);  // "true" or "false"
    case SlotInt:
      return std::to_string(slot.value.int_).size();
    case SlotFloat:
      return 24;  // conservative estimate for double string
    case SlotString:
    case SlotTypeType:
      return slot.value.gcStr != nullptr ? slot.value.gcStr->data.size() : 0;
    case SlotPtr:
      return 24;  // "<ptr:0x...>"
    case SlotCoro:
      return 10;  // "<coroutine>"
    case SlotNativeFunc:
      return 8;  // "<native>"
    case SlotException:
      return 32;  // conservative for "<file:lineno:col> message"
    default:
      return 16;  // conservative
  }
}

inline void AppendSlotStr(const Slot &slot, std::string &result) {
  switch (slot.type) {
    case SlotBool:
      result += (slot.value.bool_ ? "true" : "false");
      break;
    case SlotInt:
      result += std::to_string(slot.value.int_);
      break;
    case SlotFloat: {
      std::stringstream ss;
      ss << std::setprecision(std::numeric_limits<double>::max_digits10) << slot.value.float_;
      result += ss.str();
      break;
    }
    case SlotString:
    case SlotTypeType:
      if (slot.value.gcStr != nullptr) {
        result += slot.value.gcStr->data;
      }
      break;
    case SlotObject: {
      AppendSlotStrRecursive(slot, result, 0);
      break;
    }
    case SlotPtr: {
      char buf[32];
      snprintf(buf, sizeof(buf), "<ptr:%p>", slot.value.addr);
      result += buf;
      break;
    }
    case SlotException: {
      auto *ex = static_cast<ExceptionInfo *>(slot.value.addr);
      if (ex != nullptr) {
        result += ex->filename;
        result += ':';
        result += std::to_string(ex->lineno);
        result += ':';
        result += std::to_string(ex->colStart);
        result += ':';
        result += ' ';
        result += ex->message;
      } else {
        result += "<null exception>";
      }
      break;
    }
    case SlotCoro:
      result += "<coroutine>";
      break;
    case SlotNativeFunc:
      result += "<native>";
      break;
    default:
      result += "<unknown>";
      break;
  }
}

// StringPool and ObjectPool are replaced by GcStringPool and GcNew/GcCollector
// from gc.h

class VM {
  friend class jit::TraceRecorder;
 public:
  // Accessors for StdinReadyCallback (static function needs public access)
  void PushInputQueue(const std::string &s) { inputQueue_.push_back(s); }
  void AddStdinBlockedCoro(HeapFrame *hf) { stdinBlockedCoros_.push_back(hf); }
  void ClearStdinBlockedCoros() { stdinBlockedCoros_.clear(); }
  const std::vector<HeapFrame *> &GetStdinBlockedCoros() const { return stdinBlockedCoros_; }
  lang::EventLoop *GetEventLoop() const { return eventLoop_; }

  VM() = delete;
  VM(Compiler *compiler, bool singleFunctionMode = false);
  VM(const std::vector<Code> &codes, const std::string &filename = "<cached>", bool singleFunctionMode = false);
  // Register a native class: name, attr names, and factory function.
  void RegisterNativeClass(const std::string &name, const std::vector<std::string> &attrNames,
                           native::NativeClassFactory factory);

   virtual ~VM();

  // Pre-load module codes from Compiler to avoid runtime re-compilation/deserialization.
  // Called before Run() so InstLoadModule finds modules already in moduleRegistry_.
  void PreLoadModules(const std::unordered_map<std::string, std::vector<Code>> &moduleCodesMap);

  // Initialize event loop and register VM blocking pump
  void InitEventLoop();
  void InitNameInternIds();
  void InternCodeSymbols(size_t fromIdx);
  // VM blocking pump — runs lang::EventLoop until a coroutine is unblocked
  static void VMBlockingPump(void *ctx);

  Result Run(const std::vector<Argument> &args = std::vector<Argument>());

  // Intern a C string into the VM's string pool (for native module API)
  GcString *InternString(const char *str) { return stringPool_.Intern(str); }

  uint32_t InternName(const std::string &name) { return nameIntern_.Intern(name); }
  uint32_t InternName(const char *name) { return nameIntern_.Intern(name); }
  uint32_t FindNameId(const std::string &name) const { return nameIntern_.FindId(name); }
  const std::string &NameFromId(uint32_t id) const { return nameIntern_.GetString(id); }
  static constexpr uint32_t kUnknownNameId = StringInternTable::kUnknownId;

  uint32_t SymInternId(size_t codeIndex, ssize_t offset) const {
    return codes_[codeIndex].symInternIds[static_cast<size_t>(offset)];
  }
  uint32_t LenNameId() {
    if (lenNameId_ == 0) {
      lenNameId_ = nameIntern_.Intern("len");
    }
    return lenNameId_;
  }
  uint32_t SymInternId(ssize_t offset) const { return SymInternId(frame_->code, offset); }

  // Fast path for single-char string — uses pre-interned ASCII cache
  GcString *InternChar(char c) {
    unsigned char uc = static_cast<unsigned char>(c);
    if (uc < 128) {
      if (singleCharCache_[uc] == nullptr) {
        singleCharCache_[uc] = stringPool_.Intern(std::string(1, c));
      }
      return singleCharCache_[uc];
    }
    return stringPool_.Intern(std::string(1, c));
  }

  runtime::GraphExecutor &graphExecutor() {
    if (!graphExecutor_) {
      graphExecutor_ = std::make_unique<runtime::GraphExecutor>();
    }
    return *graphExecutor_;
  }

 private:
  // === Base instructions (instruction.list order) ===
  void InstLoadConst(ssize_t offset);
  void InstLoadName(ssize_t offset);
  void InstStoreName(ssize_t offset);
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wattributes"
  void InstLoadLocal(ssize_t offset) __attribute__((always_inline));
  void InstStoreLocal(ssize_t offset);
  void InstDeclareVar(ssize_t offset);
  void InstLoadGlobal(ssize_t offset);
  void InstStoreGlobal(ssize_t offset);
  void InstLoadIntrin(ssize_t offset);
  void InstLoadOps(ssize_t offset);
  void InstPopTop(ssize_t offset);
  void InstBinaryAdd(ssize_t offset);
  void InstBinarySub(ssize_t offset);
  void InstBinaryMul(ssize_t offset);
  void InstBinaryDiv(ssize_t offset);
  void InstBinaryMod(ssize_t offset);
  void InstBinaryBitwiseAnd(ssize_t offset);
  void InstBinaryBitwiseOr(ssize_t offset);
  void InstBinaryBitwiseXor(ssize_t offset);
  void InstBinaryShiftLeft(ssize_t offset);
  void InstBinaryShiftRight(ssize_t offset);
  void InstUnaryMinus(ssize_t offset);
  void InstUnaryNot(ssize_t offset);
  void InstDoCall(ssize_t offset);
  void InstCallIntrin(ssize_t offset);
  void InstCallOps(ssize_t offset);
  void InstReturnVal(ssize_t offset);
  void InstDefineFunc(ssize_t offset);
  void InstDefineGraph(ssize_t offset);
  void InstEnterBlock(ssize_t offset);
  void InstCompare(ssize_t offset);
  void InstJumpTrue(ssize_t offset);
  void InstJumpFalse(ssize_t offset);
  void InstJump(ssize_t offset);
  void InstCallDirect(ssize_t offset);
  void InstCallDirectLocalConstSub(ssize_t offset);
  void InstStdCin(ssize_t offset);
  void InstStdCout(ssize_t offset);
  void InstDefineClass(ssize_t offset);
  void InstNewObject(ssize_t offset);
  void InstLoadAttr(ssize_t offset);
  void InstStoreAttr(ssize_t offset);
  void InstLoadSubscript(ssize_t offset);
  void InstStoreSubscript(ssize_t offset);
  void InstLoadSlice(ssize_t offset);
  void InstStoreSlice(ssize_t offset);
  // Built-in method IDs for Inst_CallBuiltinMethod. Must match kBuiltinMethodNames_ order.
  enum BuiltinMethod : uint8_t {
    BUILTIN_APPEND = 0,
    BUILTIN_POP = 1,
    BUILTIN_ADD = 2,
    BUILTIN_CONTAINS = 3,
    BUILTIN_GET = 4,
    BUILTIN_PUT = 5,
    BUILTIN_LEN = 6,
    BUILTIN_REMOVE = 7,
  };
  static constexpr const char *kBuiltinMethodNames_[8] = {
    "append", "pop", "add", "contains", "get", "put", "len", "remove"
  };

  void InstCallMethod(ssize_t offset);
  void InstCallMethodImm(ssize_t offset);
  void InstCallBuiltinMethod(ssize_t offset);
  void InstCallMethodExplicit(ssize_t offset);
  void InstDoCallKw(ssize_t offset);
  void InstCallMethodKw(ssize_t offset);
  void InstImportModule(ssize_t offset);
  void InitImportedModule(size_t moduleCodeIndex, const std::string &moduleName, size_t pairCount, size_t argsSize);
  void InstUnaryTilde(ssize_t offset);
  void InstTryEnter(ssize_t offset);
  void InstTryExit(ssize_t offset);
  void InstThrow(ssize_t offset);
  void InstDupTop(ssize_t offset);
  void InstTypeCheck(ssize_t offset);
  void InstLoadUpvalue(ssize_t offset);
  void InstStoreUpvalue(ssize_t offset);
  void InstCo(ssize_t offset);
  void InstYield(ssize_t offset);
  void InstImportNativeModule(ssize_t offset);

  // === Coroutine scheduler ===
  static constexpr int kCoroYieldInterval = 100;
  int RunCoroSlice(HeapFrame *hf, int maxInsts);
  void RunCoroUntilDone(HeapFrame *hf);
  void CoroBlock(HeapFrame *hf);
  bool coroYieldRequested_{false};
  std::vector<HeapFrame *> readyQueue_;



  // Event loop integration — nullptr unless registered by native module (e.g. net.so)
  void (*blockingPumpFunc_)(void *ctx) = nullptr;
  void *blockingPumpCtx_ = nullptr;

  // lang::EventLoop — self-hosted event loop for VM-internal I/O (stdin, timers)
  lang::EventLoop *eventLoop_{nullptr};
  bool stdinWatching_{false};          // STDIN_FILENO registered on lang::EventLoop
  std::vector<HeapFrame *> stdinBlockedCoros_;  // Coroutines blocked on stdin read
  HeapFrame *currentCoro_ = nullptr;  // Tracks executing coroutine during RunCoroSlice

  // Coroutine exception info — preserved across stack swap for diagnostic propagation
  std::string coroExceptionMsg_;
  ssize_t coroExceptionLineno_{0};
  int coroExceptionColStart_{0};
  int coroExceptionColLen_{1};
  Slot coroExceptionValue_;

  // Coroutine GC safety — points to saved main stack during RunCoroSlice execution
  // so GcMarkRoots can trace it. nullptr when no coroutine is running.
  std::vector<Frame> *coroSavedStack_{nullptr};
  size_t coroSavedDepth_{0};

  // Native module cache — maps module name to dlopen handle + namespace Object
  struct NativeModuleEntry {
    void *dlopenHandle{nullptr};
    Object *namespaceObj{nullptr};
    LangModuleApi *api{nullptr};  // Heap-allocated, persistent API struct for native func calls
  };
  std::unordered_map<std::string, NativeModuleEntry> nativeModuleCache_;

  // Input queue for testing — fed by feedInput(), consumed by input() / readLine() / >:
  std::deque<std::string> inputQueue_;
  std::string ReadInputLine();

  // === Optimized instructions (instruction_opt.list order) ===
  void InstBinaryAddConst(ssize_t offset) __attribute__((always_inline));
  void InstBinarySubConst(ssize_t offset);
  void InstBinaryMulConst(ssize_t offset);
  void InstBinaryDivConst(ssize_t offset);
  void InstCompareJumpTrue(ssize_t offset);
  void InstCompareJumpFalse(ssize_t offset);
  void InstCompareLocalConstJumpFalse(ssize_t offset);
  void InstLoadLocalReturn(ssize_t offset);
  void InstBinaryAddReturn(ssize_t offset);
  void InstIncLocal(ssize_t offset);
  void InstIncLocalInt(ssize_t offset) __attribute__((always_inline));
  void InstIncLocalFloat(ssize_t offset);
  void InstArithAddLocal(ssize_t offset) __attribute__((always_inline));
  void InstArithSubLocal(ssize_t offset);
  void InstArithMulLocal(ssize_t offset);
  void InstArithDivLocal(ssize_t offset);
  void InstDecLocalInt(ssize_t offset);
  void InstDecLocalFloat(ssize_t offset);
  void InstMulLocalInt(ssize_t offset);
  void InstMulLocalFloat(ssize_t offset);
  void InstDivLocalInt(ssize_t offset);
  void InstDivLocalFloat(ssize_t offset);
  void InstCompareLocalLocalJumpFalse(ssize_t offset) __attribute__((always_inline));
  void InstTailCallSelf(ssize_t offset);
  void InstStoreLocalFast(ssize_t offset) __attribute__((always_inline));
#pragma GCC diagnostic pop

  void PrepareArguments(Frame &topFrame, const std::vector<Argument> &args);

  std::vector<Slot> &CurrentStack();
  std::vector<Slot> &LocalVars();
  std::vector<Slot> &GlobalVars();

  std::unordered_map<std::string, Slot> &names();

  GcStringPool &stringPool();

  const std::vector<Code> &codes() const;
  const Code &code() const;

  const std::vector<std::string> &LocalSyms() const;
  uint32_t LocalSymInternId(ssize_t offset);
  const std::vector<std::string> &GlobalSyms() const;

  const std::vector<Constant> &consts() const;
  const std::vector<InstCall> &insts() const;

  Slot *FindLoadedName(const std::string &str);
  bool SetLoadedName(const std::string &str, Slot &&slot);

  const std::string &filename() const;

 public:
  const std::vector<std::string> &GetScriptOpts() const { return scriptOpts_; }
  const std::string &GetScriptFilename() const { return scriptFilename_; }
  void SetScriptOpts(const std::vector<std::string> &opts) { scriptOpts_ = opts; }
  void SetScriptFilename(const std::string &fn) { scriptFilename_ = fn; }
  void SetJitEnabled(bool enabled) { jitEnabled_ = enabled; }
  bool IsJitEnabled() const { return jitEnabled_; }

  int GetCurrentLineno() {
    if (frame_ != nullptr && frame_->pc > 0 && frame_->pc <= insts().size()) {
      return insts()[frame_->pc - 1].lineno;
    }
    return 0;
  }

  int GetCurrentColStart() {
    if (frame_ != nullptr && frame_->pc > 0 && frame_->pc <= insts().size()) {
      return insts()[frame_->pc - 1].colStart;
    }
    return -1;
  }

  int GetCurrentColLen() {
    if (frame_ != nullptr && frame_->pc > 0 && frame_->pc <= insts().size()) {
      int len = insts()[frame_->pc - 1].colLen;
      return len >= 0 ? len : 1;
    }
    return 1;
  }

  const std::string &GetCurrentFileName() { return filename(); }

  // === Trace hook API (sys.setTrace) ===
  void SetTraceHook(const Slot &func);
  Slot GetTraceHook() const;
  void CallTraceHook(const char *event, const Slot &arg);

  // === Debug module API ===
  void SetBreakPoint(const std::string &filename, int lineno);
  void ClearBreakPoint(const std::string &filename, int lineno);
  void ClearAllBreakPoints();
  int GetBreakPointCount();
  Slot GetBreakPointAt(int index);
  int GetFrameDepth();
  int GetPausedFrameDepth() const { return debugPausedFrameDepth_; }
  Slot GetFrameInfo(int depth);
  Slot EvalInFrame(int depth, const std::string &expr);
  void SetDebugStepMode(int mode);
  void SetDebugCallback(const Slot &func);
  Slot GetDebugCallback() const;
  void CheckDebugBreak();
  void UpdateDebugActive();
  size_t LoadAlcBytecode(const std::string &alcPath, const std::string &moduleName,
                          const std::string &sourcePath = "");

  void ReportError(const std::string &msg);

  void GcMarkRoots();

  // Resume a coroutine from I/O-waiting state (called by native module API)
  void CoroUnblock(HeapFrame *hf, void *io_context);

  // Register a blocking pump function (called by native module API during init)
  void RegisterBlockingPump(void (*pump)(void *ctx), void *ctx);

  // Call a function and collect its return value (local execution loop)
  // Made public for native module API (CallFunction).
  Slot CallFunctionAndReturn(size_t codeIndex, Object *moduleObject, Upvalue **upvalues,
                             const std::vector<Slot> &callArgs);

 private:
  Slot ConvertConstType(ConstType type, const std::string &value);
  Slot ConvertConstType(const Constant &cons);
  static bool HasArgDefault(const Constant &cons);

  bool ReplaceEscapeStr(std::string &dst);

  void RunClassInit();  // Execute class initialization instructions

  bool SkipFuncDefine(const InstCall &inst, size_t &funcDefDepth);
  Slot ApplyModuleInitializerOverride(const std::string &name, Slot slot);
  void SyncModuleAttr(const std::string &name, const Slot &slot);

  // Check private access restriction: _-prefix members blocked from outside
  void CheckPrivateAccess(Object *obj, const std::string &memberName);

  // Find class code index by class name
  size_t FindClassCodeIndex(const std::string &className);

  // Lightweight args view — avoids heap allocation in hot method dispatch paths.
  // Points into the VM stack or a local buffer; does NOT own the slots.
  struct SlotArgsView {
    const Slot *data_;
    size_t size_;
    SlotArgsView(const Slot *data, size_t size) : data_(data), size_(size) {}
    bool empty() const { return size_ == 0; }
    size_t size() const { return size_; }
    const Slot &operator[](size_t i) const { return data_[i]; }
    const Slot *begin() const { return data_; }
    const Slot *end() const { return data_ + size_; }
    const Slot *data() const { return data_; }
  };

  // Handle string method dispatch
  Slot HandleStringMethod(GcString *gs, const std::string &method, const SlotArgsView &args);

  // Handle array/list method dispatch
  Slot HandleArrayMethod(Object *arr, const std::string &method, const SlotArgsView &args);

  // Handle dict/map method dispatch
  Slot HandleDictMethod(Object *dict, const std::string &method, const SlotArgsView &args);

  // Handle set method dispatch
  Slot HandleSetMethod(Object *set, const std::string &method, const SlotArgsView &args);
  Slot HandleWaitGroupMethod(Object *wg, const std::string &method, const SlotArgsView &args);

  // Core eval/exec implementation with optional dict-based namespaces
  Slot EvalOrExec(const char *codeStr, Object *globalDict, Object *localDict, bool isEval);

  // Dynamically compile and execute a code string at runtime (eval intrinsic)
  Slot EvalString(const char *codeStr);

  // Execute code string for side effects (exec intrinsic)
  void ExecString(const char *codeStr, Object *globalDict, Object *localDict);

  void DumpStack();

  bool StartGraph(const Code &code);
  void FinishGraph(const Frame &frame);
  void AddGraphParameter(const Code &code, const Slot &arg);
  bool CallCode(size_t codeIndex, size_t argsSize, Object *moduleObject, Upvalue **upvalues);
  bool TryRunRecursiveAddSub(size_t codeIndex, const Slot &arg, Slot &result);

  // Sync eval frame's names dict entries to GlobalVars. Called on frame
  // exhaustion in EvalOrExec and also from the exception handler when a
  // throw/error escapes the eval's own try/catch.
  void SyncNamesToGlobalVars(size_t savedDepth);
  void SyncNamesToDict(Object *dict);

  // Deeply re-intern all strings inside an Object (dict keys/values, array elements, set members)
  void InternDeep(Object *obj);

  std::vector<Code> codes_;

  std::string filename_;

  // Native class registration.
  struct NativeClassEntry {
    std::string name;
    std::vector<std::string> attrNames;
    std::function<Slot(VM *, const std::vector<Slot> &, const std::string &, int, int, int)> factory;
  };
  std::unordered_map<std::string, size_t> nativeClassIndex_;
  std::vector<NativeClassEntry> nativeClasses_;

  parser::ModuleLoader nativeModuleLoader_;
  GcStringPool stringPool_;
  StringInternTable nameIntern_;
  UpvaluePool upvaluePool_;
  Upvalue *openUpvalues_{nullptr};
  Upvalue *FindOrCreateOpenUpvalue(Slot *stackPtr);
  void InsertOpenUpvalue(Upvalue *uv);
  void CloseUpvaluesForFrame(Frame *frame);

  // Frame pool — preallocated array for O(1) push/pop, no unique_ptr indirection.
  static constexpr size_t kFrameStackCap = 1024;
  std::vector<Frame> frameStack_;
  size_t frameDepth_{0};  // Top of stack (0 = empty, frameDepth_ - 1 = current frame)

  Frame *frame_;

  // Push a new frame for the given codeIndex. Returns pointer to the new frame.
  // Grows frameStack_ if needed (rare after warmup due to reserve).
  Frame *PushFrame(size_t codeIndex);

  // Pop the current frame. No cleanup — caller must consume result before pop.
  void PopFrame() {
    CHECK_IF_FAIL(frameDepth_ > 0);
    --frameDepth_;
  }

  // Instruction pointer cache: avoids 3-pointer dereference chain per instruction.
  // ip_ points to current instruction, ip_end_ marks end of instruction array.
  // Updated on frame transitions and jumps.
  const InstCall *ip_{nullptr};
  const InstCall *ipEnd_{nullptr};

  // Re-anchor instruction pointer cache after frame transitions or jumps
  void AnchorIP() {
    ip_ = frame_->instsBase + frame_->pc;
    ipEnd_ = frame_->instsBase + frame_->instsCount;
  }

  std::unique_ptr<runtime::GraphExecutor> graphExecutor_;  // Lazily initialized

  bool singleFunctionMode_{false};
  std::unordered_map<size_t, Slot> moduleCache_;

  std::vector<std::string> scriptOpts_;
  std::string scriptFilename_;

  // Flag for threaded dispatch: set by InstReturnVal when it may trigger module-level exit
  bool moduleReturnedFlag_{false};

  // Exception handling state
  std::vector<ExceptionHandler> exceptionHandlers_;
  Slot thrownValue_;

  // Inline cache: key = (codeIndex << 32) | pc, value = {frameDepth, varIndex, isValid}
  // Separate from Code struct to avoid modifying const codes_
  std::unordered_map<uint64_t, std::tuple<ssize_t, ssize_t, bool>> inlineCache_;
  // Store inline cache: key = (codeIndex << 32) | pc, value = {frameDepth, varIndex, isVars}
  std::unordered_map<uint64_t, std::tuple<ssize_t, ssize_t, bool>> storeCache_;
  // Single-char cache for str[i] subscript — pre-interned ASCII chars (0-127)
  // Avoids Intern hash lookup + GcNew for the most common character access pattern.
  GcString *singleCharCache_[128]{nullptr};

  // Method name cache for pointer-comparison dispatch in InstCallMethod.
  // Lazy-initialized via CachedMethodName(). Each entry is the interned char* for
  // a well-known built-in method name, enabling O(1) method dispatch.
  mutable const char *methodNameCache_[8]{nullptr};
  uint32_t lenNameId_{0};
  const char *CachedMethodName(int id) {
    if (methodNameCache_[id] == nullptr) {
      GcString *gs = stringPool_.Intern(kBuiltinMethodNames_[id]);
      methodNameCache_[id] = gs->data.c_str();
    }
    return methodNameCache_[id];
  }

  // Eval/exec compilation cache: key = code string, value = compiled codes.
  // Avoids re-lexing/re-parsing/re-compiling the same eval/exec string on
  // repeated calls (e.g., inside a loop or in a REPL).
  struct EvalCacheEntry {
    std::vector<Code> codes;  // Compiled codes (strings already interned)
    size_t moduleSymCount;    // codes_[0].symbols.size() at cache time
  };
  std::unordered_map<std::string, EvalCacheEntry> evalCache_;

  // Map: class code index -> defining module namespace object.
  // Used in InstCallMethod to set the correct moduleObject for instance method calls,
  // ensuring InstLoadGlobal resolves symbols against the defining module's symbol pool
  // rather than inheriting from the caller's module.
  std::unordered_map<size_t, Object *> classDefiningModule_;

  // Module registry: maps module name to its loaded code entry index in codes_.
  // Modules are loaded dynamically at runtime (like eval/exec), appended to codes_
  // with index remapping. Each module's .alc cache contains module-local indices only.
  std::unordered_map<std::string, size_t> moduleRegistry_;  // moduleName -> codeIndex of module entry code in codes_
  std::unordered_map<std::string, size_t>
    moduleSourcePathToIndex_;  // canonical .al path -> codeIndex (file-path dedup)

  // Keep BytecodeCache objects alive for standalone .alc module string lifetime
  std::vector<std::unique_ptr<compiler::BytecodeCache>> alcCachePool_;

  // Dynamically load a module's codes into codes_ and remap indices.
  // Returns the absolute code index of the module's entry code in codes_.
  // This follows the same pattern as EvalOrExec: append + remap.
  size_t LoadModuleCodes(const std::vector<Code> &moduleCodes, const std::string &moduleName);

  // Intern string constant pointers into VM's stringPool_ for lifetime stability.
  void StabilizeConstants(std::vector<Constant> &constants);

  // === Trace hook (sys.setTrace) ===
  Slot traceHook_;            // The installed trace function (SlotFunction when active, SlotVoid when not)
  bool traceActive_{false};   // Quick check — zero-cost branch when false
  int lastTraceLineno_{0};    // Tracks line changes to suppress redundant "line" events

  // === Debug module (breakpoint, stepping) ===
  struct BreakPoint {
    std::string filename;
    int lineno;
  };
  std::vector<BreakPoint> breakPoints_;
  Slot debugCallback_;    // The debug hook function (called when breakpoint/step triggers)
  bool debugActive_{false};  // Quick check — zero-cost branch when no hook installed
  int debugStepMode_{0};  // 0=continue, 1=step into, 2=step over
  int stepOverFrameDepth_{0};  // For step-over: original frame depth at step command
  int debugPausedFrameDepth_{0};  // Frame depth at the point where debug paused (excluding callback frames)
  bool debugPaused_{false};    // True when VM is paused at a breakpoint/step

  // === JIT (Just-In-Time Compilation) ===
  bool jitEnabled_{true};
  std::unordered_map<uint64_t, uint32_t> hotCounters_;
  static constexpr uint32_t kHotThreshold = 1000;
  std::unordered_map<uint64_t, jit::Trace *> jitTraceCache_;
  std::unordered_set<uint64_t> untraceable_;
  jit::TraceRecorder *jitRecorder_{nullptr};
  bool jitRecording_{false};
  static VM *currentVmForJit_;
  static constexpr uint64_t JitHotKey(size_t codeIndex, size_t pc) {
    return (static_cast<uint64_t>(codeIndex) << 32) | static_cast<uint64_t>(pc);
  }
  bool IsJitTraceableLoop(size_t codeIndex, size_t loopPc);

 public:
  static VM *GetCurrentVmForJit() { return currentVmForJit_; }
  void HandleJitSideExit(size_t codeIndex, uint32_t pc, uint32_t exitId);
 };

#define BINARY_OP(OpName, OpSymbol)                                                                                    \
  void VM::InstBinary##OpName(ssize_t offset) {                                                                        \
    if (CurrentStack().size() < 2) {                                                                                   \
      throw RuntimeError("error: stack too small for binary " #OpSymbol " (" #OpName ")", GetCurrentFileName(),        \
                         GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());                                \
    }                                                                                                                  \
    Slot rhs = std::move(CurrentStack().back());                                                                       \
    CurrentStack().pop_back();                                                                                         \
    Slot lhs = std::move(CurrentStack().back());                                                                       \
    CurrentStack().pop_back();                                                                                         \
    if (lhs.type == SlotInt && rhs.type == SlotInt) {                                                                  \
      auto lhsVal = lhs.value.int_;                                                                                    \
      auto rhsVal = rhs.value.int_;                                                                                    \
      if (rhsVal == 0 && strcmp(#OpSymbol, "/") == 0) {                                                                \
        throw RuntimeError("error: division by zero", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),  \
                           GetCurrentColLen());                                                                        \
      }                                                                                                                \
      if (strcmp(#OpSymbol, "/") == 0) {                                                                               \
        auto res = (double)lhsVal / (double)rhsVal;                                                                    \
        Slot slot;                                                                                                     \
        slot.type = SlotFloat;                                                                                         \
        slot.value.float_ = res;                                                                                       \
        LOG_OUT << "result: " << ToString(lhs) << ' ' << #OpSymbol << ' ' << ToString(rhs) << " = " << ToString(slot); \
        CurrentStack().emplace_back(std::move(slot));                                                                  \
      } else {                                                                                                         \
        auto res = lhsVal OpSymbol rhsVal;                                                                             \
        Slot slot;                                                                                                     \
        slot.type = SlotInt;                                                                                           \
        slot.value.int_ = res;                                                                                         \
        LOG_OUT << "result: " << ToString(lhs) << ' ' << #OpSymbol << ' ' << ToString(rhs) << " = " << ToString(slot); \
        CurrentStack().emplace_back(std::move(slot));                                                                  \
      }                                                                                                                \
    } else if (lhs.type == SlotFloat && rhs.type == SlotFloat) {                                                       \
      auto lhsVal = lhs.value.float_;                                                                                  \
      auto rhsVal = rhs.value.float_;                                                                                  \
      if (rhsVal == 0.0 && strcmp(#OpSymbol, "/") == 0) {                                                              \
        throw RuntimeError("error: division by zero", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),  \
                           GetCurrentColLen());                                                                        \
      }                                                                                                                \
      auto res = lhsVal OpSymbol rhsVal;                                                                               \
      Slot slot;                                                                                                       \
      slot.type = SlotFloat;                                                                                           \
      slot.value.float_ = res;                                                                                         \
      LOG_OUT << "result: " << ToString(lhs) << ' ' << #OpSymbol << ' ' << ToString(rhs) << " = " << ToString(slot);   \
      CurrentStack().emplace_back(std::move(slot));                                                                    \
    } else if (lhs.type == SlotInt && rhs.type == SlotFloat) {                                                         \
      auto lhsVal = lhs.value.int_;                                                                                    \
      auto rhsVal = rhs.value.float_;                                                                                  \
      if (rhsVal == 0.0 && strcmp(#OpSymbol, "/") == 0) {                                                              \
        throw RuntimeError("error: division by zero", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),  \
                           GetCurrentColLen());                                                                        \
      }                                                                                                                \
      auto res = ((double)lhsVal)OpSymbol rhsVal;                                                                      \
      Slot slot;                                                                                                       \
      slot.type = SlotFloat;                                                                                           \
      slot.value.float_ = res;                                                                                         \
      LOG_OUT << "result: " << ToString(lhs) << ' ' << #OpSymbol << ' ' << ToString(rhs) << " = " << ToString(slot);   \
      CurrentStack().emplace_back(std::move(slot));                                                                    \
    } else if (lhs.type == SlotFloat && rhs.type == SlotInt) {                                                         \
      auto lhsVal = lhs.value.float_;                                                                                  \
      auto rhsVal = rhs.value.int_;                                                                                    \
      if (rhsVal == 0 && strcmp(#OpSymbol, "/") == 0) {                                                                \
        throw RuntimeError("error: division by zero", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),  \
                           GetCurrentColLen());                                                                        \
      }                                                                                                                \
      auto res = lhsVal OpSymbol((double)rhsVal);                                                                      \
      Slot slot;                                                                                                       \
      slot.type = SlotFloat;                                                                                           \
      slot.value.float_ = res;                                                                                         \
      LOG_OUT << "result: " << ToString(lhs) << ' ' << #OpSymbol << ' ' << ToString(rhs) << " = " << ToString(slot);   \
      CurrentStack().emplace_back(std::move(slot));                                                                    \
    } else if (lhs.type == SlotString || rhs.type == SlotString) {                                                     \
      if (strcmp(#OpSymbol, "+") != 0) {                                                                               \
        throw RuntimeError("error: only '+' is supported for string operation", GetCurrentFileName(),                  \
                           GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());                              \
      }                                                                                                                \
      GcGuard _g;                                                                                                     \
      std::string result;                                                                                              \
      result.reserve(GetSlotStrLen(lhs) + GetSlotStrLen(rhs));                                                         \
      AppendSlotStr(lhs, result);                                                                                      \
      AppendSlotStr(rhs, result);                                                                                      \
      GcString *gs = stringPool_.StoreUnique(std::move(result));                                                       \
      Slot slot = Slot::WrapString(gs);                                                                                \
      LOG_OUT << "result: " << ToString(lhs) << ' ' << #OpSymbol << ' ' << ToString(rhs) << " = " << ToString(slot);   \
      CurrentStack().emplace_back(std::move(slot));                                                                    \
    } else {                                                                                                           \
      throw RuntimeError("error: unsupported types for binary operation[" #OpSymbol "]: {" + ToString(lhs) + ", " +    \
                           ToString(rhs) + "}",                                                                        \
                         GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());          \
    }                                                                                                                  \
  }

// Unary minus operation (negate value)
#define UNARY_MINUS_OP()                                                                                               \
  void VM::InstUnaryMinus(ssize_t offset) {                                                                            \
    if (CurrentStack().empty()) {                                                                                      \
      throw RuntimeError("error: stack is empty for unary minus", GetCurrentFileName(), GetCurrentLineno(),            \
                         GetCurrentColStart(), GetCurrentColLen());                                                    \
    }                                                                                                                  \
    Slot val = std::move(CurrentStack().back());                                                                       \
    CurrentStack().pop_back();                                                                                         \
    Slot result;                                                                                                       \
    if (val.type == SlotInt) {                                                                                         \
      result.type = SlotInt;                                                                                           \
      result.value.int_ = -val.value.int_;                                                                             \
    } else if (val.type == SlotFloat) {                                                                                \
      result.type = SlotFloat;                                                                                         \
      result.value.float_ = -val.value.float_;                                                                         \
    } else {                                                                                                           \
      throw RuntimeError("error: unary minus only supports int or float, got: " + ToString(val), GetCurrentFileName(), \
                         GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());                                \
    }                                                                                                                  \
    LOG_OUT << "unary minus: -" << ToString(val) << " = " << ToString(result);                                         \
    CurrentStack().emplace_back(std::move(result));                                                                    \
  }

// Unary logical not operation (invert boolean)
#define UNARY_NOT_OP()                                                                                        \
  void VM::InstUnaryNot(ssize_t offset) {                                                                     \
    if (CurrentStack().empty()) {                                                                             \
      throw RuntimeError("error: stack is empty for unary not", GetCurrentFileName(), GetCurrentLineno(),     \
                         GetCurrentColStart(), GetCurrentColLen());                                           \
    }                                                                                                         \
    Slot val = std::move(CurrentStack().back());                                                              \
    CurrentStack().pop_back();                                                                                \
    Slot result;                                                                                              \
    result.type = SlotBool;                                                                                   \
    if (val.type == SlotBool) {                                                                               \
      result.value.bool_ = !val.value.bool_;                                                                  \
    } else if (val.type == SlotVoid) {                                                                        \
      result.value.bool_ = true;                                                                              \
    } else if (val.type == SlotInt) {                                                                         \
      result.value.bool_ = (val.value.int_ == 0);                                                             \
    } else if (val.type == SlotFloat) {                                                                       \
      result.value.bool_ = (val.value.float_ == 0.0);                                                         \
    } else {                                                                                                  \
      throw RuntimeError("error: unary not only supports bool, int or float, got: " + ToString(val),          \
                         GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen()); \
    }                                                                                                         \
    LOG_OUT << "unary not: not " << ToString(val) << " = " << ToString(result);                               \
    CurrentStack().emplace_back(std::move(result));                                                           \
  }

#define COMPARE_OP(CompareOpSymbol)                                                                                    \
  bool operator CompareOpSymbol(const Slot &lhs, const Slot &rhs) {                                                    \
    if (lhs.type == SlotInt && rhs.type == SlotInt) {                                                                  \
      auto lhsVal = lhs.value.int_;                                                                                    \
      auto rhsVal = rhs.value.int_;                                                                                    \
      auto res = lhsVal CompareOpSymbol rhsVal;                                                                        \
      LOG_OUT << "compare II result: " << (res ? "true" : "false") << ", " << ToString(lhs) << ' ' << #CompareOpSymbol \
              << ' ' << ToString(rhs);                                                                                 \
      return res;                                                                                                      \
    } else if (lhs.type == SlotFloat && rhs.type == SlotFloat) {                                                       \
      auto lhsVal = lhs.value.float_;                                                                                  \
      auto rhsVal = rhs.value.float_;                                                                                  \
      auto res = lhsVal CompareOpSymbol rhsVal;                                                                        \
      LOG_OUT << "compare FF result: " << (res ? "true" : "false") << ", " << ToString(lhs) << ' ' << #CompareOpSymbol \
              << ' ' << ToString(rhs);                                                                                 \
      return res;                                                                                                      \
    } else if (lhs.type == SlotInt && rhs.type == SlotFloat) {                                                         \
      auto lhsVal = lhs.value.int_;                                                                                    \
      auto rhsVal = rhs.value.float_;                                                                                  \
      auto res = ((double)lhsVal)CompareOpSymbol rhsVal;                                                               \
      LOG_OUT << "compare IF result: " << (res ? "true" : "false") << ", " << ToString(lhs) << ' ' << #CompareOpSymbol \
              << ' ' << ToString(rhs);                                                                                 \
      return res;                                                                                                      \
    } else if (lhs.type == SlotFloat && rhs.type == SlotInt) {                                                         \
      auto lhsVal = lhs.value.float_;                                                                                  \
      auto rhsVal = rhs.value.int_;                                                                                    \
      auto res = lhsVal CompareOpSymbol((double)rhsVal);                                                               \
      LOG_OUT << "compare FI result: " << (res ? "true" : "false") << ", " << ToString(lhs) << ' ' << #CompareOpSymbol \
              << ' ' << ToString(rhs);                                                                                 \
      return res;                                                                                                      \
    } else if (lhs.type == SlotString && rhs.type == SlotString) {                                                     \
      int cmp_res;                                                                                                      \
      if (lhs.value.gcStr == rhs.value.gcStr) {                                                                         \
        cmp_res = 0;                                                                                                    \
      } else {                                                                                                          \
        cmp_res = strcmp(lhs.value.gcStr->c_str(), rhs.value.gcStr->c_str());                                           \
      }                                                                                                                 \
      auto res = cmp_res CompareOpSymbol 0;                                                                             \
      LOG_OUT << "compare STR result: " << (res ? "true" : "false") << ", " << ToString(lhs) << ' '                    \
              << #CompareOpSymbol << ' ' << ToString(rhs);                                                             \
      return res;                                                                                                      \
    } else if (lhs.type == SlotBool && rhs.type == SlotBool) {                                                         \
      auto lhsVal = lhs.value.bool_;                                                                                   \
      auto rhsVal = rhs.value.bool_;                                                                                   \
      auto res = lhsVal CompareOpSymbol rhsVal;                                                                        \
      LOG_OUT << "compare BB result: " << (res ? "true" : "false") << ", " << ToString(lhs) << ' ' << #CompareOpSymbol \
              << ' ' << ToString(rhs);                                                                                 \
      return res;                                                                                                      \
    } else if (lhs.type == SlotTypeType && rhs.type == SlotTypeType) {                                                 \
      auto res = strcmp(lhs.value.gcStr->c_str(), rhs.value.gcStr->c_str()) CompareOpSymbol 0;                         \
      LOG_OUT << "compare TT result: " << (res ? "true" : "false") << ", " << ToString(lhs) << ' ' << #CompareOpSymbol \
              << ' ' << ToString(rhs);                                                                                 \
      return res;                                                                                                      \
    } else if (lhs.type == SlotVoid && rhs.type == SlotVoid) {                                                         \
      bool res = (strcmp(#CompareOpSymbol, "==") == 0);                                                                \
      LOG_OUT << "compare VV result: " << (res ? "true" : "false") << ", " << ToString(lhs) << ' ' << #CompareOpSymbol \
              << ' ' << ToString(rhs);                                                                                 \
      return res;                                                                                                      \
    } else if (lhs.type == SlotVoid || rhs.type == SlotVoid) {                                                         \
      bool res = (strcmp(#CompareOpSymbol, "!=") == 0);                                                                \
      LOG_OUT << "compare VX result: " << (res ? "true" : "false") << ", " << ToString(lhs) << ' ' << #CompareOpSymbol \
              << ' ' << ToString(rhs);                                                                                 \
      return res;                                                                                                      \
    } else if (lhs.type == SlotException && rhs.type == SlotException) {                                               \
      bool res = (strcmp(#CompareOpSymbol, "==") == 0) ? (lhs.value.addr == rhs.value.addr) : true;                    \
      if (strcmp(#CompareOpSymbol, "!=") == 0) res = (lhs.value.addr != rhs.value.addr);                               \
      LOG_OUT << "compare EX result: " << (res ? "true" : "false") << ", " << ToString(lhs) << ' ' << #CompareOpSymbol \
              << ' ' << ToString(rhs);                                                                                 \
      return res;                                                                                                      \
    } else if (lhs.type == SlotPtr && rhs.type == SlotPtr) {                                                             \
      bool res = (strcmp(#CompareOpSymbol, "==") == 0) ? (lhs.value.addr == rhs.value.addr) : true;                    \
      if (strcmp(#CompareOpSymbol, "!=") == 0) res = (lhs.value.addr != rhs.value.addr);                               \
      LOG_OUT << "compare PP result: " << (res ? "true" : "false") << ", " << ToString(lhs) << ' ' << #CompareOpSymbol \
              << ' ' << ToString(rhs);                                                                                 \
      return res;                                                                                                      \
    } else if (lhs.type == SlotNativeClass && rhs.type == SlotNativeClass) {                                           \
      bool res = (strcmp(#CompareOpSymbol, "==") == 0) ? (lhs.value.offset == rhs.value.offset) : true;                \
      if (strcmp(#CompareOpSymbol, "!=") == 0) res = (lhs.value.offset != rhs.value.offset);                           \
      LOG_OUT << "compare NC result: " << (res ? "true" : "false") << ", " << ToString(lhs) << ' ' << #CompareOpSymbol \
              << ' ' << ToString(rhs);                                                                                 \
      return res;                                                                                                      \
    } else if (lhs.type == SlotObject && rhs.type == SlotObject) {                                                     \
      bool res = (strcmp(#CompareOpSymbol, "==") == 0) ? (lhs.value.addr == rhs.value.addr) : true;                    \
      if (strcmp(#CompareOpSymbol, "!=") == 0) res = (lhs.value.addr != rhs.value.addr);                               \
      LOG_OUT << "compare OO result: " << (res ? "true" : "false") << ", " << ToString(lhs) << ' ' << #CompareOpSymbol \
              << ' ' << ToString(rhs);                                                                                 \
      return res;                                                                                                      \
    } else if (lhs.type == rhs.type) {                                                                                 \
      /* Same unhandled type: compare by offset/addr */                                                                \
      bool res = (strcmp(#CompareOpSymbol, "==") == 0) ? (lhs.value.offset == rhs.value.offset) : true;                \
      if (strcmp(#CompareOpSymbol, "!=") == 0) res = (lhs.value.offset != rhs.value.offset);                           \
      LOG_OUT << "compare TT result: " << (res ? "true" : "false") << ", " << ToString(lhs) << ' ' << #CompareOpSymbol \
              << ' ' << ToString(rhs);                                                                                 \
      return res;                                                                                                      \
    } else {                                                                                                           \
      /* Different types: != is true, == is false, ordering is false */                                                \
      bool res = (strcmp(#CompareOpSymbol, "!=") == 0);                                                                \
      LOG_OUT << "compare XX result: " << (res ? "true" : "false") << ", " << ToString(lhs) << ' ' << #CompareOpSymbol \
              << ' ' << ToString(rhs);                                                                                 \
      return res;                                                                                                      \
    }                                                                                                                  \
  }
// Slot conversion helpers (defined in module_api.cc)
LangSlot ConvertVmSlotToAlangSlot(VM *vm, const Slot &slot);
Slot ConvertAlangSlotToVmSlot(VM *vm, const LangSlot &aslot);
void CleanupUnconsumedArgs(LangSlot *args, size_t count);
void FreeLangSlotString(const char *str);
void ConsumeLangSlotGCRef(const LangSlot &resultSlot, const LangSlot *alangArgs, size_t argsSize);
void FreeLangSlotFunction(LangSlot &slot);
void GcTraceCallResultRetainers(GcCollector &gc);
void PushLangSlotScope();
void PopLangSlotScope();

// RAII guard for LangSlot scope — ensures PopLangSlotScope is called on scope exit
// (including exception paths).
class LangSlotScopeGuard {
 public:
  LangSlotScopeGuard() { PushLangSlotScope(); }
  ~LangSlotScopeGuard() { PopLangSlotScope(); }
  LangSlotScopeGuard(const LangSlotScopeGuard &) = delete;
  LangSlotScopeGuard &operator=(const LangSlotScopeGuard &) = delete;
};

}  // namespace vm
}  // namespace lang
#endif  // __VM_VM_H__
