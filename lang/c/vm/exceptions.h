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

#ifndef __VM_EXCEPTIONS_H__
#define __VM_EXCEPTIONS_H__

// Exception types extracted from vm.h: the C++ Exception class
// hierarchy (user-thrown values), the ExceptionInfo GC payload for
// SlotException slots, the class-hierarchy tables that drive catch
// filters, and the slot value-rendering family (GetSlotStr et al -
// rendering lives here because typed-value rendering must see
// ExceptionInfo and the class-name tables).

#include "vm/slot.h"
#include "vm/gc.h"
#include "ops/ops_name.h"

#include <charconv>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <exception>
#include <iomanip>
#include <limits>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

namespace lang {
namespace vm {

// Typed value for exception extension attributes (.path, .errno, .position...).
// Stores plain C++ values - NOT GC slots - so ExceptionInfo needs no child
// tracing. Strings are owned by the map entry itself.
struct ExceptionAttrValue {
  enum Kind { INT, FLOAT, STR } kind = INT;
  int64_t intVal = 0;
  double floatVal = 0;
  std::string strVal;

  static ExceptionAttrValue FromInt(int64_t v) {
    ExceptionAttrValue a;
    a.kind = INT;
    a.intVal = v;
    return a;
  }
  static ExceptionAttrValue FromFloat(double v) {
    ExceptionAttrValue a;
    a.kind = FLOAT;
    a.floatVal = v;
    return a;
  }
  static ExceptionAttrValue FromStr(std::string v) {
    ExceptionAttrValue a;
    a.kind = STR;
    a.strVal = std::move(v);
    return a;
  }
};

// One ALang call-stack frame recorded when an exception's call chain is
// captured. The frame stores the code-table index and the instruction
// position; the function name, file and line resolve from the code table on
// read (the code table only grows, so an index stays valid for the process
// lifetime).
struct ExceptionFrame {
  size_t codeIndex{0};
  size_t pc{0};
};

// The ALang call chain of one exception: innermost frame first, at most
// kMaxExceptionStackFrames frames kept, plus the frame depth at capture time
// so a renderer can report how many outer frames were dropped. Fixed-size
// storage keeps the throw path allocation-free: every throw pays one plain
// struct copy instead of heap allocations. Plain data - no GC slots, so
// ExceptionInfo and HeapFrame need no extra child tracing.
constexpr size_t kMaxExceptionStackFrames = 32;
struct ExceptionCallStack {
  ExceptionFrame frames[kMaxExceptionStackFrames];
  size_t frameCount{0};
  size_t totalDepth{0};
};

// Identity match for the raw-exception chain buffer: a heap-backed value
// matches by object identity, an immediate by type and value. Used to decide
// whether traceback(e) inside a catch body refers to the recorded raw
// exception.
inline bool RawExceptionValueMatches(const Slot &recorded, const Slot &current) {
  if (recorded.Type() != current.Type()) {
    return false;
  }
  switch (recorded.Type()) {
    case SlotObject:
    case SlotException:
    case SlotString:
    case SlotBytes:
    case SlotFunction:
    case SlotNativeFunc:
    case SlotIterator:
      return recorded.GetPtr() != nullptr && recorded.GetPtr() == current.GetPtr();
    case SlotInt:
      return recorded.GetInt() == current.GetInt();
    case SlotFloat:
      return recorded.GetFloat() == current.GetFloat();
    case SlotBool:
      return recorded.GetBool() == current.GetBool();
    default:
      return false;
  }
}

// Exception base class - used for user-thrown values (throw expr)
class Exception : public std::exception {
  std::string message_;
  Slot value_;
  ssize_t lineno_;
  int colStart_;
  int colLen_;
  std::string filename_;
  std::string className_;  // Exception subclass name (empty = default)
  // Extension attributes for typed errors (.path, .errno, .position, ...).
  // Populated from RaiseError extension attributes; copied into ExceptionInfo when routed.
  std::unordered_map<std::string, ExceptionAttrValue> extAttrs_;

 public:
  // Default-constructed empty exception: exists for the per-executor fast
  // transport record (VMExec::transportedException_), a reusable slot that
  // TrThrow move-assigns into before longjmp'ing to the dispatch landing.
  Exception() : Exception(std::string(), 0, 0, 1) {}
  Exception(const std::string &msg, ssize_t lineno, int colStart = 0, int colLen = 1)
      : message_(msg), value_(Slot::Void()), lineno_(lineno), colStart_(colStart), colLen_(colLen) {}
  Exception(const std::string &msg, ssize_t lineno, int colStart, int colLen, const Slot &val)
      : message_(msg), value_(val), lineno_(lineno), colStart_(colStart), colLen_(colLen) {}
  const char *what() const noexcept override { return message_.c_str(); }
  const Slot &value() const noexcept { return value_; }
  ssize_t lineno() const noexcept { return lineno_; }
  int colStart() const noexcept { return colStart_; }
  int colLen() const noexcept { return colLen_; }
  const std::string &filename() const noexcept { return filename_; }
  void setFilename(const std::string &f) { filename_ = f; }
  const std::string &className() const noexcept { return className_; }
  void setClassName(const std::string &name) { className_ = name; }
  // Re-attach a caught payload (a raw thrown value transported through the
  // native-call pending-error slot): the handler search keeps a non-void
  // value as the catchable raw value, exactly like the original throw.
  void setPayload(const Slot &v) { value_ = v; }
  const std::unordered_map<std::string, ExceptionAttrValue> &extAttrs() const noexcept { return extAttrs_; }
  void setExtAttr(const std::string &name, ExceptionAttrValue val) { extAttrs_[name] = std::move(val); }
  virtual bool isRuntimeError() const noexcept { return false; }
  // Panic marker (panic()/recover()): panic unwinding skips
  // catch handlers and runs finally landing pads only.
  bool isPanic() const noexcept { return panic_; }
  void setPanic(bool v) noexcept { panic_ = v; }
  bool panic_{false};
  // Uncatchable: skip non-finally catch handlers during unwinding (gated-mode
  // exit()), but keep the class's own uncaught flow (SystemExit's exit-code
  // contract) instead of the fatal-panic path.
  bool isUncatchable() const noexcept { return uncatchable_; }
  void setUncatchable(bool v) noexcept { uncatchable_ = v; }
  bool uncatchable_{false};
  // Coroutine-fault redelivery marker (set by ThrowCoroFault): the thrower
  // is re-raising ANOTHER coroutine's fault at its observation point. The
  // unobserved-fault accounting transfers along the chain: the re-raising
  // coroutine inherits the obligation so a fault chain terminates either at
  // a real observer (consumed) or at the deferred exit fatal (counted).
  bool isCoroFaultRedelivery() const noexcept { return coroFaultRedelivery_; }
  void setCoroFaultRedelivery(bool v) noexcept { coroFaultRedelivery_ = v; }
  bool coroFaultRedelivery_{false};
  // The ALang call chain this exception carries. Throw sites start empty;
  // the first handler search captures the live frames and stamps them here
  // so a rethrow (which rebuilds the C++ exception) keeps the original
  // chain. Coroutine-fault redelivery stamps the faulting coroutine's chain.
  const ExceptionCallStack &capturedFrames() const noexcept { return capturedFrames_; }
  void setCapturedFrames(const ExceptionCallStack &frames) {
    capturedFrames_ = frames;
    hasCapturedFrames_ = true;
  }
  bool hasCapturedFrames() const noexcept { return hasCapturedFrames_; }
  ExceptionCallStack capturedFrames_;
  bool hasCapturedFrames_{false};
};

// RuntimeError - VM runtime errors (type mismatch, div by zero, etc.)
class RuntimeError : public Exception {
 public:
  RuntimeError(const std::string &msg, const std::string &filename, ssize_t lineno, int colStart, int colLen)
      : Exception(msg, lineno, colStart, colLen) {
    setClassName("RuntimeError");
    if (!filename.empty()) {
      setFilename(filename);
    }
  }
  RuntimeError(const std::string &msg, const std::string &filename, ssize_t lineno, int colStart, int colLen,
               const Slot &val)
      : Exception(msg, lineno, colStart, colLen, val) {
    setClassName("RuntimeError");
    if (!filename.empty()) {
      setFilename(filename);
    }
  }
  bool isRuntimeError() const noexcept override { return true; }
};

// ArithmeticError - base for numeric computation errors
class ArithmeticError : public Exception {
 public:
  ArithmeticError(const std::string &msg, const std::string &filename, ssize_t lineno, int colStart, int colLen)
      : Exception(msg, lineno, colStart, colLen) {
    setClassName("ArithmeticError");
    if (!filename.empty()) {
      setFilename(filename);
    }
  }
};

// ZeroDivisionError - division or modulo by zero
class ZeroDivisionError : public ArithmeticError {
 public:
  ZeroDivisionError(const std::string &msg, const std::string &filename, ssize_t lineno, int colStart, int colLen)
      : ArithmeticError(msg, filename, lineno, colStart, colLen) {
    setClassName("ZeroDivisionError");
  }
};

// TimeoutError - a bounded wait (coro wait, waitAll/waitAny) exceeded its
// deadline. The waited coroutine itself keeps running; only this observation
// failed.
class TimeoutError : public RuntimeError {
 public:
  TimeoutError(const std::string &msg, const std::string &filename, ssize_t lineno, int colStart, int colLen)
      : RuntimeError(msg, filename, lineno, colStart, colLen) {
    setClassName("TimeoutError");
  }
};

// CapabilityError - the capability gate denied a side-effecting operation
// (design/ai_safety_plan.md). Carries .capability ("fs.write", "net.connect",
// ...) and .resource (the path/host/name) so agent hosts can catch and
// degrade instead of crashing.
class CapabilityError : public Exception {
 public:
  CapabilityError(const std::string &msg, const std::string &filename, ssize_t lineno, int colStart, int colLen,
                  const std::string &capability, const std::string &resource)
      : Exception(msg, lineno, colStart, colLen) {
    setClassName("CapabilityError");
    if (!filename.empty()) {
      setFilename(filename);
    }
    setExtAttr("capability", ExceptionAttrValue::FromStr(capability));
    setExtAttr("resource", ExceptionAttrValue::FromStr(resource));
  }
};

// BudgetExceededError - a VM-native resource budget (wall-clock time, heap,
// output volume) ran out. Soft budgets throw this catchable error so agent
// hosts can wrap up gracefully; hard budgets terminate via the watchdog.
class BudgetExceededError : public Exception {
 public:
  BudgetExceededError(const std::string &msg, const std::string &filename, ssize_t lineno, int colStart, int colLen,
                      const std::string &kind)
      : Exception(msg, lineno, colStart, colLen) {
    setClassName("BudgetExceededError");
    if (!filename.empty()) {
      setFilename(filename);
    }
    setExtAttr("kind", ExceptionAttrValue::FromStr(kind));
  }
};

// CancelledError - injected at cooperative cancellation points after
// c.cancel() (slice start / native park resume).
class CancelledError : public RuntimeError {
 public:
  CancelledError(const std::string &msg, const std::string &filename, ssize_t lineno, int colStart, int colLen)
      : RuntimeError(msg, filename, lineno, colStart, colLen) {
    setClassName("CancelledError");
  }
};

// ChannelClosedError - send/recv on a closed channel (Go's channel-panic
// equivalent). recv throws only when the channel is closed AND drained.
class ChannelClosedError : public RuntimeError {
 public:
  ChannelClosedError(const std::string &msg, const std::string &filename, ssize_t lineno, int colStart, int colLen)
      : RuntimeError(msg, filename, lineno, colStart, colLen) {
    setClassName("ChannelClosedError");
  }
};

// NameError - name resolution failure (undefined symbol, use before assignment)
class NameError : public Exception {
 public:
  NameError(const std::string &msg, const std::string &filename, ssize_t lineno, int colStart, int colLen)
      : Exception(msg, lineno, colStart, colLen) {
    setClassName("NameError");
    if (!filename.empty()) {
      setFilename(filename);
    }
  }
};

// IndexError - sequence subscript out of range (includes empty-container pops)
class IndexError : public Exception {
 public:
  IndexError(const std::string &msg, const std::string &filename, ssize_t lineno, int colStart, int colLen)
      : Exception(msg, lineno, colStart, colLen) {
    setClassName("IndexError");
    if (!filename.empty()) {
      setFilename(filename);
    }
  }
};

// KeyError - mapping key not found
class KeyError : public Exception {
 public:
  KeyError(const std::string &msg, const std::string &filename, ssize_t lineno, int colStart, int colLen)
      : Exception(msg, lineno, colStart, colLen) {
    setClassName("KeyError");
    if (!filename.empty()) {
      setFilename(filename);
    }
  }
};

// TypeError - operation applied to an unsuitable type (args, operands, receivers)
class TypeError : public Exception {
 public:
  TypeError(const std::string &msg, const std::string &filename, ssize_t lineno, int colStart, int colLen)
      : Exception(msg, lineno, colStart, colLen) {
    setClassName("TypeError");
    if (!filename.empty()) {
      setFilename(filename);
    }
  }
};

// ValueError - acceptable type but unacceptable value
class ValueError : public Exception {
 public:
  ValueError(const std::string &msg, const std::string &filename, ssize_t lineno, int colStart, int colLen)
      : Exception(msg, lineno, colStart, colLen) {
    setClassName("ValueError");
    if (!filename.empty()) {
      setFilename(filename);
    }
  }
};

// AttributeError - attribute/method lookup failure on an object
class AttributeError : public Exception {
 public:
  AttributeError(const std::string &msg, const std::string &filename, ssize_t lineno, int colStart, int colLen)
      : Exception(msg, lineno, colStart, colLen) {
    setClassName("AttributeError");
    if (!filename.empty()) {
      setFilename(filename);
    }
  }
};

// ImportError - module resolution/load failure at runtime (native library or
// precompiled bytecode module)
class ImportError : public Exception {
 public:
  ImportError(const std::string &msg, const std::string &filename, ssize_t lineno, int colStart, int colLen)
      : Exception(msg, lineno, colStart, colLen) {
    setClassName("ImportError");
    if (!filename.empty()) {
      setFilename(filename);
    }
  }
};

// EOFError - input stream exhausted (feedInput(void) / redirected file at
// EOF). Reserved in the taxonomy for the read-API EOF reform; wired by the
// typed >:x slot read (InstStdCin).
class EOFError : public Exception {
 public:
  EOFError(const std::string &msg, const std::string &filename, ssize_t lineno, int colStart, int colLen)
      : Exception(msg, lineno, colStart, colLen) {
    setClassName("EOFError");
    if (!filename.empty()) {
      setFilename(filename);
    }
  }
};

// NotImplementedError - reserved feature reached at runtime
class NotImplementedError : public Exception {
 public:
  NotImplementedError(const std::string &msg, const std::string &filename, ssize_t lineno, int colStart, int colLen)
      : Exception(msg, lineno, colStart, colLen) {
    setClassName("NotImplementedError");
    if (!filename.empty()) {
      setFilename(filename);
    }
  }
};

// OverflowError - numeric overflow (math.pow, int conversion out of int64 range)
class OverflowError : public Exception {
 public:
  OverflowError(const std::string &msg, const std::string &filename, ssize_t lineno, int colStart, int colLen)
      : Exception(msg, lineno, colStart, colLen) {
    setClassName("OverflowError");
    if (!filename.empty()) {
      setFilename(filename);
    }
  }
};

// AssertionError - assert failure
class AssertionError : public Exception {
 public:
  AssertionError(const std::string &msg, ssize_t lineno, int colStart, int colLen)
      : Exception(msg, lineno, colStart, colLen) {
    setClassName("AssertionError");
  }
};

// StopIteration - iterator exhausted (next() past the end)
class StopIteration : public Exception {
 public:
  StopIteration(const std::string &msg, const std::string &filename, ssize_t lineno, int colStart, int colLen)
      : Exception(msg, lineno, colStart, colLen) {
    setClassName("StopIteration");
    if (!filename.empty()) {
      setFilename(filename);
    }
  }
};

// SystemExit - thrown by sys.exit()/exit() (replaces std::exit)
class SystemExit : public Exception {
 public:
  SystemExit(const std::string &msg, const std::string &filename, ssize_t lineno, int colStart, int colLen)
      : Exception(msg, lineno, colStart, colLen) {
    setClassName("SystemExit");
    if (!filename.empty()) {
      setFilename(filename);
    }
  }
};

// Exception info: stores caught exception metadata for SlotException slots.
struct ExceptionInfo {
  GcHeader header;
  std::string filename;
  std::string message;
  std::string className;  // Exception subclass name (e.g. "FileNotFoundError"); empty = "Exception"
  ssize_t lineno;
  int colStart;
  int colLen;
  // Extension attributes set by typed throws (e.g. OSError .path/.errno,
  // JSONDecodeError .position/.line/.col/.doc). Exposed via e.<name>.
  std::unordered_map<std::string, ExceptionAttrValue> extAttrs;
  // panic()/recover(): panic marker + the original panic payload (GC-traced).
  bool panic{false};
  Slot payload;
  // The ALang call chain captured when this exception first reached a
  // handler search (before the frames were popped). Empty until captured.
  ExceptionCallStack stack;
};

template <>
struct GcTypeFor<lang::vm::ExceptionInfo> {
  static constexpr GcType value = GcType_ExceptionInfo;
};

// Exception class hierarchy: maps subclass name -> parent class name.
// Used by InstTypeCheck for MRO-based catch matching and by the native-class
// registration so every built-in exception type is user-constructible
// (`throw TimeoutError("...")`, catch filters already match the same table).
// "Exception" is the root (parent = "").
inline const std::unordered_map<std::string, const char *> &ExceptionHierarchy() {
  static const std::unordered_map<std::string, const char *> hierarchy = {
    {"RuntimeError", "Exception"},
    {"SystemExit", "Exception"},
    {"StopIteration", "Exception"},
    {"Error", "Exception"},
    {"AssertionError", "Error"},
    {"AttributeError", "Exception"},
    {"TypeError", "Error"},
    {"ValueError", "Error"},
    {"ArithmeticError", "Exception"},
    {"ZeroDivisionError", "ArithmeticError"},
    {"OverflowError", "ArithmeticError"},
    {"DomainError", "ArithmeticError"},
    {"FloatingPointError", "ArithmeticError"},
    {"NameError", "Exception"},
    {"LookupError", "Exception"},
    {"IndexError", "LookupError"},
    {"KeyError", "LookupError"},
    {"NotImplementedError", "RuntimeError"},
    {"RecursionError", "RuntimeError"},
    {"CapabilityError", "Error"},
    {"BudgetExceededError", "Error"},
    {"MemoryError", "Exception"},
    {"KeyboardInterrupt", "Exception"},
    {"ImportError", "Exception"},
    {"EOFError", "Exception"},
    {"OSError", "Error"},
    {"FileNotFoundError", "OSError"},
    {"PermissionError", "OSError"},
    {"FileInUseError", "OSError"},
    {"FileExistsError", "OSError"},
    {"IsADirectoryError", "OSError"},
    {"NotADirectoryError", "OSError"},
    {"TimeoutError", "OSError"},
    {"ConnectionError", "OSError"},
    {"ConnectionRefusedError", "ConnectionError"},
    {"VerifyError", "ConnectionError"},
    {"ConnectionResetError", "ConnectionError"},
    {"BrokenPipeError", "ConnectionError"},
    {"DnsError", "OSError"},
    {"ProcessError", "OSError"},
    {"ParseError", "Error"},
    {"JSONDecodeError", "ParseError"},
    {"RegexError", "ParseError"},
    {"SyntaxError", "ParseError"},
    {"UnicodeError", "ValueError"},
    {"ChannelClosedError", "RuntimeError"},
    {"CancelledError", "RuntimeError"},
    {"Exception", ""},
  };
  return hierarchy;
}

// Deterministic iteration order for registration sites: the global symbol
// pool order must be stable across compiles (bytecode caches embed their
// own pool, but reproducible builds keep diagnostics comparable).
inline std::vector<std::string> ExceptionClassNames() {
  std::vector<std::string> names;
  names.reserve(ExceptionHierarchy().size());
  for (const auto &entry : ExceptionHierarchy()) {
    names.push_back(entry.first);
  }
  std::sort(names.begin(), names.end());
  return names;
}

inline const char *ExceptionParent(const std::string &className) {
  const auto &hierarchy = ExceptionHierarchy();
  auto it = hierarchy.find(className);
  if (it != hierarchy.end()) {
    return it->second;
  }
  return nullptr;
}

// Check if className is a subclass of (or equal to) expectedType.
inline bool IsExceptionSubclassOf(const std::string &className, const std::string &expectedType) {
  std::string current = className.empty() ? std::string("Exception") : className;
  for (int i = 0; i < 32 && !current.empty(); ++i) {  // depth limit to prevent cycles
    if (current == expectedType) {
      return true;
    }
    const char *parent = ExceptionParent(current);
    if (parent == nullptr || parent[0] == '\0') {
      return false;
    }
    current = parent;
  }
  return false;
}

// Typed exception string representations include the
// class name ("<file:line:col>: <TypeName>: <message>") so caught-str output
// matches the top-level ReportException rendering. Only the root Exception
// class and user-thrown plain values render bare ("<file:line:col>: <message>").
inline bool ExceptionStrIncludesClassName(const ExceptionInfo *info) {
  return info != nullptr && !info->className.empty() && info->className != "Exception";
}

inline const char *GetSlotTypeStr(const Slot &slot) {
  switch (slot.Type()) {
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
    case SlotBytes: {
      return "bytes";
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
    case SlotIterator: {
      return "iterator";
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
      auto *info = reinterpret_cast<ExceptionInfo *>(slot.GetPtr());
      if (info != nullptr && !info->className.empty()) {
        return info->className.c_str();
      }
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
  // Canonical lowercase spellings only (plus the `string` alias) - case
  // variants are rejected at compile time by the annotation legality check.
  if (typeName == "int") {
    return SlotInt;
  } else if (typeName == "float") {
    return SlotFloat;
  } else if (typeName == "bool") {
    return SlotBool;
  } else if (typeName == "string" || typeName == "str") {
    return SlotString;
  } else if (typeName == "bytes") {
    return SlotBytes;
  } else if (typeName == "list") {
    return SlotObject;  // list is stored as Object with listData
  } else if (typeName == "set") {
    return SlotObject;  // set is stored as Object with setData
  } else if (typeName == "dict") {
    return SlotObject;  // dict is stored as Object with dictData
  } else if (typeName == "tensor") {
    return SlotTensor;
  } else if (typeName == "void") {
    return SlotVoid;
  }
  return SlotInvalid;  // Unknown type
}

void AppendSlotStrRecursive(const Slot &slot, std::string &result, int depth = 0);

// Shortest round-trip float rendering: std::to_chars (chars_format::general)
// produces the shortest digit string that parses back to the same double,
// so str(x)/repr(x)/fstr agree and repr(1.0000001) is "1.0000001" instead
// of the fixed-6-decimals trim that collapsed it to "1". Environments
// without floating-point to_chars fall back to the max_digits10 form
// (round-trip safe, just not shortest).
inline std::string FloatToShortest(double d) {
  char buf[64];
  auto res = std::to_chars(buf, buf + sizeof(buf), d);
  return std::string(buf, res.ptr);
}

inline void GetSlotStr(const Slot &slot, std::stringstream &ss) {
  switch (slot.Type()) {
    case SlotBool: {
      ss << (slot.GetBool() ? "true" : "false");
      break;
    }
    case SlotInt: {
      ss << std::to_string(slot.GetInt());
      break;
    }
    case SlotFloat: {
      ss << FloatToShortest(slot.GetFloat());
      break;
    }
    case SlotString: {
      GcString *gs = slot.GetString();
      if (gs) {
        ss << gs->data;
      }
      break;
    }
    case SlotBytes: {
      GcBytes *gb = slot.GetBytes();
      if (gb) {
        ss.write(gb->data.data(), gb->data.size());
      }
      break;
    }
    case SlotObject: {
      std::string tmp;
      AppendSlotStrRecursive(slot, tmp, 0);
      ss << tmp;
      break;
    }
    case SlotFunction: {
      ss << "function:" << slot.GetCallable();
      break;
    }
    case SlotGraph: {
      ss << "graph:" << slot.GetCallable();
      break;
    }
    case SlotClass: {
      ss << "class:" << slot.GetCallable();
      break;
    }
    case SlotNativeClass: {
      ss << "native:" << slot.GetNativeClassIndex();
      break;
    }
    case SlotModule: {
      ss << "module:" << slot.GetOffset();
      break;
    }
    case SlotVoid: {
      ss << "void";
      break;
    }
    case SlotTensor: {
      ss << "tensor:" << slot.GetObject();
      break;
    }
    case SlotOps: {
      ss << "ops:" << ops::ToStr(slot.GetOp());
      break;
    }
    case SlotIntrinsic: {
      ss << "intrinsic:" << slot.GetObject();
      break;
    }
    case SlotTypeType: {
      GcString *gs = slot.GetString();
      if (gs) {
        ss << gs->data;
      }
      break;
    }
    case SlotPtr: {
      ss << "<ptr:" << slot.GetPtr() << ">";
      break;
    }
    case SlotException: {
      auto *ex = slot.GetException();
      if (ex != nullptr) {
        ss << ex->filename << ":" << ex->lineno << ":" << ex->colStart << ": ";
        if (ExceptionStrIncludesClassName(ex)) {
          ss << ex->className << ": ";
        }
        ss << ex->message;
      } else {
        ss << "<null exception>";
      }
      break;
    }
    case SlotIterator: {
      ss << "<iterator>";
      break;
    }
    case SlotInvalid: {
      ss << "<invalid>";
      break;
    }
    default:
      ss << "<unknown>(" << slot.Type() << ")";
  }
}

inline std::string ToString(const Slot &slot) {
  std::stringstream ss;
  GetSlotStr(slot, ss);
  return ss.str();
}

// Fast string helpers for concatenation (avoid stringstream overhead)
inline size_t GetSlotStrLen(const Slot &slot) {
  switch (slot.Type()) {
    case SlotBool:
      return (slot.GetBool() ? 4 : 5);
    case SlotInt:
      return std::to_string(slot.GetInt()).size();
    case SlotFloat:
      return 24;
    case SlotString:
    case SlotTypeType: {
      GcString *gs = slot.GetString();
      return gs != nullptr ? gs->data.size() : 0;
    }
    case SlotBytes: {
      GcBytes *gb = slot.GetBytes();
      return gb != nullptr ? gb->data.size() : 0;
    }
    case SlotPtr:
      return 24;
    case SlotCoro:
      return 10;
    case SlotNativeFunc:
      return 8;
    case SlotException:
      return 56;  // "<file:line:col>[: ClassName]: message" hint (reserve only)
    case SlotIterator:
      return 8;  // "<iterator>"
    default:
      return 16;
  }
}

// Codepoint count of a string slot's buffer, carried over from the buffer's
// construction (GcString caches it). String+string concat sums the two
// operands' counts instead of rewalking the whole result - see the
// trusted-count GcString constructors. Only the string cases are provided:
// mixed-type concat forms (bool/int/float renderings, bytes payloads) keep
// the validating constructor.
inline size_t GetSlotCodepointCount(const Slot &slot) {
  GcString *gs = slot.GetString();
  return gs != nullptr ? gs->CodepointCount() : 0;
}

// True when the slot's string buffer carries at least one raw invalid UTF-8
// sequence (external bytes, e.g. a readRaw result). String+string concat must
// not carry the summed codepoint count over such operands: raw bytes from
// adjacent pieces can join into a valid sequence, so the joined buffer
// re-decodes to fewer codepoints than the sum and len()/s[i] would disagree
// with ==/ord. See GcString::hasInvalidBytes.
inline bool SlotStrHasInvalidBytes(const Slot &slot) {
  GcString *gs = slot.GetString();
  return gs != nullptr && gs->hasInvalidBytes;
}

template <typename CharAlloc>
inline void AppendSlotStr(const Slot &slot, std::basic_string<char, std::char_traits<char>, CharAlloc> &result) {
  switch (slot.Type()) {
    case SlotBool:
      result += (slot.GetBool() ? "true" : "false");
      break;
    case SlotInt:
      result += std::to_string(slot.GetInt());
      break;
    case SlotFloat: {
      result += FloatToShortest(slot.GetFloat());
      break;
    }
    case SlotString:
    case SlotTypeType: {
      GcString *gs = slot.GetString();
      if (gs != nullptr) {
        result.append(gs->data.data(), gs->data.size());
      }
      break;
    }
    case SlotBytes: {
      GcBytes *gb = slot.GetBytes();
      if (gb != nullptr) {
        result.append(gb->data.data(), gb->data.size());
      }
      break;
    }
    case SlotObject: {
      std::string tmp;
      AppendSlotStrRecursive(slot, tmp, 0);
      result.append(tmp);
      break;
    }
    case SlotPtr: {
      char buf[32];
      snprintf(buf, sizeof(buf), "<ptr:%p>", slot.GetPtr());
      result += buf;
      break;
    }
    case SlotException: {
      auto *ex = slot.GetException();
      if (ex != nullptr) {
        result += ex->filename;
        result += ':';
        result += std::to_string(ex->lineno);
        result += ':';
        result += std::to_string(ex->colStart);
        result += ':';
        result += ' ';
        if (ExceptionStrIncludesClassName(ex)) {
          result += ex->className;
          result += ": ";
        }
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
    case SlotIterator:
      result += "<iterator>";
      break;
    case SlotFunction:
    case SlotGraph:
    case SlotClass: {
      // Mirror GetSlotStr's rendering exactly (fstr must agree with str):
      // the ostream path streams the callable pointer, i.e. hex %p form.
      const char *kind = slot.Type() == SlotFunction ? "function:" : (slot.Type() == SlotGraph ? "graph:" : "class:");
      char ptrBuf[32];
      snprintf(ptrBuf, sizeof(ptrBuf), "%p", slot.GetCallable());
      result += kind;
      result += ptrBuf;
      break;
    }
    case SlotNativeClass: {
      result += "native:";
      result += std::to_string(slot.GetNativeClassIndex());
      break;
    }
    case SlotModule:
      result += "module:";
      result += std::to_string(slot.GetOffset());
      break;
    case SlotVoid:
      result += "void";
      break;
    case SlotTensor: {
      char ptrBuf[32];
      snprintf(ptrBuf, sizeof(ptrBuf), "%p", slot.GetObject());
      result += "tensor:";
      result += ptrBuf;
      break;
    }
    case SlotOps:
      result += "ops:";
      result += ops::ToStr(slot.GetOp());
      break;
    case SlotIntrinsic: {
      char ptrBuf[32];
      snprintf(ptrBuf, sizeof(ptrBuf), "%p", slot.GetObject());
      result += "intrinsic:";
      result += ptrBuf;
      break;
    }
    default:
      result += "<unknown>";
      break;
  }
}

// String pools live in gc.h (GcStringPool, GcNew/GcCollector).

}  // namespace vm
}  // namespace lang
#endif  // __VM_EXCEPTIONS_H__
