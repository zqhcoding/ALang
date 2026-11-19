#!al
# Symbol imports from built-in runtime modules bind the module namespace
# object instead of the symbol value (SPEC 13.1.3: "a symbol import's alias
# binds the symbol value itself - no namespace needed").
#
# Intended: import time.monotonicMs as M binds the monotonicMs function
# value; an unknown member raises at the import, matching source-module
# symbol-import semantics (AttributeError on the import statement).
#
# Observed (measured, pre-fix binary): type(M).name == "object" -- the
# symbol part of the import is silently dropped and the alias holds the
# runtime module namespace; calling the alias raises
# "TypeError: expected callable slot, got: object" at the call site.
# The same drop affects the capability governance facade (SPEC 27.9),
# and unknown members bind the namespace instead of raising.

function Check(name, cond) {
  if cond {
    <: "  PASS: " + name + "\n"
  } else {
    <: "  FAIL: " + name + "\n"
    exit(1)
  }
}

import time.monotonicMs as M
Check("time.monotonicMs alias binds a function", type(M).name == "function")
Check("time.monotonicMs alias is callable", M() > 0)

import time.monotonicMs
Check("time.monotonicMs bare symbol import binds a function", type(monotonicMs).name == "function")

import capability.query as Q
Check("capability.query alias binds a function", type(Q).name == "function")
Check("capability.query alias dispatches the policy verdict", Q("fs.read") == true)

function ImportUnknownTimeSymbol() {
  import time.NoSuchMemberHere as T
  return T
}

caught = false
try {
  ImportUnknownTimeSymbol()
} catch e {
  caught = true
}
Check("unknown runtime-module symbol raises at import", caught)

<: "=== runtime-module symbol import guards passed ===\n"
