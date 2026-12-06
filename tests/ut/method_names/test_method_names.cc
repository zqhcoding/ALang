// Unit test for the builtin method-name suggestion tables
// (lang/c/vm/core/builtin/method_names.h). The tables feed the did-you-mean
// suggestions at the "unknown X method" throw sites, so every entry must be
// a name the type actually dispatches. Names rejected by a dedicated
// guiding-error stub in the dispatch chain (old spellings like rFind or
// to_string) stay out of the table; suggesting them back to the caller
// would be nonsense.

#include <cassert>
#include <cstdio>
#include <cstring>

#include "vm/core/builtin/method_names.h"

using lang::vm::kBytesMethods;
using lang::vm::kDictMethods;
using lang::vm::kListMethods;
using lang::vm::kSetMethods;
using lang::vm::kStringMethods;

template <typename Table>
static void CheckAbsent(const Table &table, const char *deadName, const char *label) {
  for (const char *name : table) {
    assert(std::strcmp(name, deadName) != 0 && label);
  }
}

template <typename Table>
static void CheckPresent(const Table &table, const char *liveName, const char *label) {
  for (const char *name : table) {
    if (std::strcmp(name, liveName) == 0) {
      return;
    }
  }
  assert(false && label);
}

int main() {
  // Guiding-error stubs in the dispatch chains: rejected spellings are
  // never suggestion candidates.
  CheckAbsent(kStringMethods, "rFind", "kStringMethods");
  CheckAbsent(kStringMethods, "rStrip", "kStringMethods");
  CheckAbsent(kStringMethods, "startswith", "kStringMethods");
  CheckAbsent(kStringMethods, "endswith", "kStringMethods");
  CheckAbsent(kListMethods, "to_string", "kListMethods");
  CheckAbsent(kDictMethods, "to_string", "kDictMethods");
  CheckAbsent(kSetMethods, "to_list", "kSetMethods");
  CheckAbsent(kSetMethods, "to_string", "kSetMethods");

  // Dispatched names (including the deliberate alias spellings) stay listed.
  CheckPresent(kStringMethods, "byteLen", "kStringMethods");
  CheckPresent(kStringMethods, "rfind", "kStringMethods");
  CheckPresent(kStringMethods, "rstrip", "kStringMethods");
  CheckPresent(kStringMethods, "startsWith", "kStringMethods");
  CheckPresent(kStringMethods, "endsWith", "kStringMethods");
  CheckPresent(kStringMethods, "len", "kStringMethods");
  CheckPresent(kStringMethods, "length", "kStringMethods");
  CheckPresent(kListMethods, "toString", "kListMethods");
  CheckPresent(kDictMethods, "toString", "kDictMethods");
  CheckPresent(kSetMethods, "toList", "kSetMethods");
  CheckPresent(kSetMethods, "toString", "kSetMethods");
  CheckPresent(kBytesMethods, "decode", "kBytesMethods");
  CheckPresent(kBytesMethods, "hex", "kBytesMethods");

  printf("method names UT passed\n");
  return 0;
}
