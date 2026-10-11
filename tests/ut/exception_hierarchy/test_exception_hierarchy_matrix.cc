// Unit tests for the exception class hierarchy tables in lang/c/vm/vm.h
// (ExceptionHierarchy / ExceptionParent / ExceptionClassNames /
// IsExceptionSubclassOf / ExceptionStrIncludesClassName, plus the
// GetSlotTypeStr / GetSlotTypeFromName type-name mappers). The hierarchy
// drives catch-filter matching (InstTypeCheck) and native exception-class
// registration; a wrong parent edge silently breaks `catch (OSError)` for
// its subclasses, which .al tests only sample - the full matrix is pinned
// here.
//
// Heavy UT (needs_lang_obj): the table functions live in vm.h whose inline
// chains reference gc.cc/vm.cc symbols (same build contract as
// tests/ut/recursive_addsub).

#include "vm/vm.h"

#include <cassert>
#include <cstdio>
#include <string>
#include <unordered_set>
#include <vector>

using namespace lang;
using lang::vm::ExceptionClassNames;
using lang::vm::ExceptionHierarchy;
using lang::vm::ExceptionInfo;
using lang::vm::ExceptionParent;
using lang::vm::ExceptionStrIncludesClassName;
using lang::vm::GcNew;
using lang::vm::GetSlotTypeFromName;
using lang::vm::GetSlotTypeStr;
using lang::vm::IsExceptionSubclassOf;
using lang::vm::Slot;
using lang::vm::SlotBool;
using lang::vm::SlotFloat;
using lang::vm::SlotInt;
using lang::vm::SlotInvalid;
using lang::vm::SlotObject;
using lang::vm::SlotString;
using lang::vm::SlotTensor;
using lang::vm::SlotVoid;

namespace {

void TestHierarchyIntegrity() {
  const auto &h = ExceptionHierarchy();
  // The table is a proper tree: every parent is itself a key, and only the
  // root maps to "".
  size_t roots = 0;
  for (const auto &entry : h) {
    if (entry.second == std::string("")) {
      ++roots;
      continue;
    }
    if (h.find(entry.second) == h.end()) {
      fprintf(stderr, "FAIL: parent '%s' of '%s' is not in the hierarchy\n", entry.second, entry.first.c_str());
      assert(false);
    }
  }
  assert(roots == 1);  // exactly one root: Exception
  assert(h.find("Exception") != h.end());
  assert(std::string(h.at("Exception")) == "");
  // Enough breadth to be the documented builtin set.
  assert(h.size() >= 40);
  printf("PASS: exception hierarchy integrity (%zu classes)\n", h.size());
}

void TestExceptionParentLookup() {
  assert(std::string(ExceptionParent("ValueError")) == "Error");
  assert(std::string(ExceptionParent("Error")) == "Exception");
  assert(std::string(ExceptionParent("Exception")) == "");
  assert(std::string(ExceptionParent("FileNotFoundError")) == "OSError");
  // Unknown classes have no parent (nullptr), never a fabricated one.
  assert(ExceptionParent("NotARealError") == nullptr);
  assert(ExceptionParent("") == nullptr);
  printf("PASS: exception parent lookup\n");
}

void TestClassNamesSortedUniqueComplete() {
  std::vector<std::string> names = ExceptionClassNames();
  const auto &h = ExceptionHierarchy();
  assert(names.size() == h.size());
  // Sorted (deterministic registration order).
  for (size_t i = 1; i < names.size(); ++i) {
    assert(names[i - 1] < names[i]);
  }
  // Unique and complete.
  std::unordered_set<std::string> seen(names.begin(), names.end());
  assert(seen.size() == names.size());
  for (const auto &entry : h) {
    assert(seen.count(entry.first) == 1);
  }
  assert(seen.count("Exception") == 1);
  assert(seen.count("TimeoutError") == 1);
  printf("PASS: exception class names sorted/unique/complete\n");
}

void TestSubclassMatrix() {
  struct Case {
    const char *cls;
    const char *of;
    bool expect;
  };
  const Case cases[] = {
    // Reflexive.
    {"ValueError", "ValueError", true},
    {"Exception", "Exception", true},
    // Direct parent edges.
    {"ValueError", "Error", true},
    {"Error", "Exception", true},
    {"ZeroDivisionError", "ArithmeticError", true},
    {"KeyError", "LookupError", true},
    {"NotImplementedError", "RuntimeError", true},
    {"JSONDecodeError", "ParseError", true},
    {"FileNotFoundError", "OSError", true},
    // Grandparent and deeper chains.
    {"ValueError", "Exception", true},
    {"FileNotFoundError", "OSError", true},
    {"FileNotFoundError", "Error", true},
    {"FileNotFoundError", "Exception", true},
    {"ConnectionRefusedError", "ConnectionError", true},
    {"ConnectionRefusedError", "OSError", true},
    {"ConnectionRefusedError", "Exception", true},
    {"UnicodeError", "ValueError", true},
    {"UnicodeError", "Error", true},
    // Negative: siblings and unrelated branches.
    {"ValueError", "TypeError", false},
    {"KeyError", "ValueError", false},
    {"IndexError", "KeyError", false},
    {"ZeroDivisionError", "LookupError", false},
    {"TimeoutError", "ConnectionError", false},
    {"DnsError", "ConnectionError", false},
    {"NotImplementedError", "ValueError", false},
    // Root is nobody's subclass except itself.
    {"Exception", "ValueError", false},
    {"Exception", "OSError", false},
    // Unknown class never matches anything.
    {"NotARealError", "Exception", false},
    {"NotARealError", "Error", false},
  };
  for (const Case &c : cases) {
    bool got = IsExceptionSubclassOf(c.cls, c.of);
    if (got != c.expect) {
      fprintf(stderr, "FAIL: IsExceptionSubclassOf(\"%s\", \"%s\") = %d (want %d)\n", c.cls, c.of,
              static_cast<int>(got), static_cast<int>(c.expect));
      assert(false);
    }
  }
  // Empty class name is treated as the root Exception.
  assert(IsExceptionSubclassOf("", "Exception"));
  assert(!IsExceptionSubclassOf("", "Error"));
  printf("PASS: exception subclass matrix (%zu cases)\n", sizeof(cases) / sizeof(cases[0]));
}

void TestExceptionStrIncludesClassName() {
  assert(!ExceptionStrIncludesClassName(nullptr));  // null payload
  ExceptionInfo bare;
  bare.className = "";
  assert(!ExceptionStrIncludesClassName(&bare));  // untyped payload
  ExceptionInfo root;
  root.className = "Exception";
  assert(!ExceptionStrIncludesClassName(&root));  // the root renders bare
  ExceptionInfo typed;
  typed.className = "FileNotFoundError";
  assert(ExceptionStrIncludesClassName(&typed));  // typed renders "<...>: <Type>: msg"
  printf("PASS: exception str class-name inclusion\n");
}

void TestGetSlotTypeFromName() {
  assert(GetSlotTypeFromName("int") == SlotInt);
  assert(GetSlotTypeFromName("float") == SlotFloat);
  assert(GetSlotTypeFromName("bool") == SlotBool);
  assert(GetSlotTypeFromName("string") == SlotString);
  assert(GetSlotTypeFromName("str") == SlotString);  // alias
  assert(GetSlotTypeFromName("bytes") == lang::vm::SlotBytes);
  assert(GetSlotTypeFromName("list") == SlotObject);
  assert(GetSlotTypeFromName("dict") == SlotObject);
  assert(GetSlotTypeFromName("set") == SlotObject);
  assert(GetSlotTypeFromName("tensor") == SlotTensor);
  assert(GetSlotTypeFromName("void") == SlotVoid);
  // Unknown / non-canonical spellings are rejected (annotation legality is
  // checked at compile time; the runtime mapper must not guess).
  assert(GetSlotTypeFromName("List") == SlotInvalid);
  assert(GetSlotTypeFromName("INTEGER") == SlotInvalid);
  assert(GetSlotTypeFromName("nosuchtype") == SlotInvalid);
  assert(GetSlotTypeFromName("") == SlotInvalid);
  printf("PASS: slot type name mapping\n");
}

void TestGetSlotTypeStr() {
  assert(std::string(GetSlotTypeStr(Slot::Int(1))) == "int");
  assert(std::string(GetSlotTypeStr(Slot::Float(1.0))) == "float");
  assert(std::string(GetSlotTypeStr(Slot::Bool(true))) == "bool");
  assert(std::string(GetSlotTypeStr(Slot::Void())) == "void");
  assert(std::string(GetSlotTypeStr(Slot::Ptr(nullptr))) == "ptr");
  assert(std::string(GetSlotTypeStr(Slot::Ops(lang::ops::Op_add))) == "ops");
  assert(std::string(GetSlotTypeStr(Slot::Intrinsic(lang::vm::intrinsic::IntrinsicType_len))) == "intrinsic");
  assert(std::string(GetSlotTypeStr(Slot::NativeClass(2))) == "class");
  // Exception payloads render their concrete class name.
  auto *typed = GcNew<ExceptionInfo>();
  typed->className = "TimeoutError";
  assert(std::string(GetSlotTypeStr(Slot::Exception(typed))) == "TimeoutError");
  auto *bare = GcNew<ExceptionInfo>();
  assert(std::string(GetSlotTypeStr(Slot::Exception(bare))) == "exception");
  printf("PASS: slot type str rendering\n");
}

}  // namespace

int main() {
  TestHierarchyIntegrity();
  TestExceptionParentLookup();
  TestClassNamesSortedUniqueComplete();
  TestSubclassMatrix();
  TestExceptionStrIncludesClassName();
  TestGetSlotTypeFromName();
  TestGetSlotTypeStr();
  printf("All exception hierarchy tests passed.\n");
  return 0;
}
