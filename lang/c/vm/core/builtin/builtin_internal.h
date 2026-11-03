#ifndef __VM_CORE_BUILTIN_INTERNAL_H__
#define __VM_CORE_BUILTIN_INTERNAL_H__

// Shared helpers for the builtin container-method modules (core/builtin/)
// and the instruction/intrinsic call paths that still live in vm.cc.
// Definitions: DecodeUtf8Bytes in bytes_methods.cc, IsLegalContainerKey in
// dict_methods.cc.

#include "vm/vm.h"

namespace lang {
namespace vm {

// Decode a UTF-8 byte sequence into a string. In "replace" mode invalid
// bytes become U+FFFD; in "strict" mode the first invalid sequence throws.
// Returns false if strict mode hit an invalid byte (caller throws).
// errors: 0 = replace (U+FFFD), 1 = strict (report), 2 = ignore (drop).
bool DecodeUtf8Bytes(const std::string_view &raw, GcStrData &out, bool strict, int errors = 0);

// Dict keys / set members must be value types with stable hashing (spec
// 10.1 closed key list). See dict_methods.cc for the full rationale.
bool IsLegalContainerKey(const Slot &s);

// GC temp-root guard for accumulator-style container methods (list
// sum/join, dict aggregation): pins the in-progress result slot that lives
// only in a C++ local, invisible to GcMarkRoots.
struct AccRootGuard {
  GcHeader *root = nullptr;
  void Set(const Slot &s) {
    GcHeader *h = s.GcPtr();
    if (h == root) {
      return;
    }
    if (root != nullptr) {
      GcCollector::instance().RemoveTempRoot(root);
    }
    root = h;
    if (root != nullptr) {
      GcCollector::instance().AddTempRoot(root);
    }
  }
  ~AccRootGuard() {
    if (root != nullptr) {
      GcCollector::instance().RemoveTempRoot(root);
    }
  }
};

}  // namespace vm
}  // namespace lang
#endif  // __VM_CORE_BUILTIN_INTERNAL_H__
