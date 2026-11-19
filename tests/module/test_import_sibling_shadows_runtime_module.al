#!al
# A user source module named like a built-in runtime module must win the
# bare-name resolution: "Inside a module, importing a sibling module can
# omit the path ... looks for utils/string.al first" (SPEC 13.1.2), and the
# file search order puts "the current file's directory" first (SPEC 20.7.6).
#
# The fixture sibling capability.al carries a Probe() marker returning
# "ok:sibling" plus a SIBLING_MARKER variable. The built-in capability
# governance facade (SPEC 27.9) exposes only query/request/revoke, so any
# binding that resolves the facade instead of the fixture fails these
# checks.
#
# Observed (measured, pre-fix binary): import capability.Probe as P binds
# the facade namespace object and the call site raises "TypeError:
# expected callable slot, got: object"; plain import capability binds the
# facade, so capability.Probe raises "object has no attribute 'Probe'".
# Expected: both forms resolve the sibling file and bind its members.

function Check(name, cond) {
  if cond {
    <: "  PASS: " + name + "\n"
  } else {
    <: "  FAIL: " + name + "\n"
    exit(1)
  }
}

import capability.Probe as P
Check("sibling capability.al wins the dot-symbol import", type(P).name == "function")
Check("sibling Probe marker returned", P() == "ok:sibling")

import capability
Check("sibling module variable visible through the namespace", capability.SIBLING_MARKER == "sibling-module")
Check("sibling Probe visible through the namespace", capability.Probe() == "ok:sibling")

<: "=== sibling-first resolution guards passed ===\n"
