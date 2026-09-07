// Unit tests for pack.h's IsSafeModuleRelPath (bundle layout path
// validation, M-3). The parser accepts '..' segments in import statements,
// so module names must be validated before they are joined onto bundle or
// extraction directories on the write side (--bundle/--pack) and before
// manifest-relative paths are joined on the read side (LoadBundleModules).

#include "cli/pack.h"

#include <cassert>
#include <cstdio>
#include <string>

using lang::pack::IsSafeModuleRelPath;

static void ExpectSafe(const char *name, bool safe) {
  if (IsSafeModuleRelPath(name) != safe) {
    fprintf(stderr, "FAIL: IsSafeModuleRelPath(\"%s\") should be %s\n", name, safe ? "safe" : "unsafe");
    assert(false);
  }
}

int main() {
  // Legit shapes: identifiers, hierarchical names, dots inside segments.
  ExpectSafe("main", true);
  ExpectSafe("subpkg/helper", true);
  ExpectSafe("a/b/c/d", true);
  ExpectSafe("utils.helpers", true);
  ExpectSafe("v2/router", true);

  // Traversal and layout escapes.
  ExpectSafe("", false);
  ExpectSafe("..", false);
  ExpectSafe(".", false);
  ExpectSafe("../evil", false);
  ExpectSafe("a/../b", false);
  ExpectSafe("a/./b", false);
  ExpectSafe("a/../..", false);
  ExpectSafe("/abs", false);
  ExpectSafe("a//b", false);
  ExpectSafe("a/", false);
  ExpectSafe("./a", false);

  // Windows-flavored escapes.
  ExpectSafe("a\\b", false);
  ExpectSafe("C:/x", false);
  ExpectSafe("C:x", false);

  // Control characters / DEL.
  ExpectSafe("a\001b", false);
  ExpectSafe("a\177b", false);

  // Length cap.
  std::string longName(5000, 'a');
  ExpectSafe(longName.c_str(), false);
  std::string okLong(4000, 'a');
  ExpectSafe(okLong.c_str(), true);

  printf("pack path validation tests passed\n");
  return 0;
}
