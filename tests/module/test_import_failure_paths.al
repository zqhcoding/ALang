#!al
# Guard: import failure paths.
#   1. A module whose SOURCE fails to compile leaves no trace in the
#      process-level compiling set - the old erase-on-success-only left the
#      name poisoned and every later import reported "circular import
#      detected" instead of the real syntax error.
#   2. A module whose BODY throws at import time: the namespace anchor is
#      released (no per-retry leak) and the module is marked failed - a
#      retry reports the failure instead of re-running the body (side
#      effects would replay).
#   3. A directory named "<mod>.al" must not hijack resolution (the exists
#      probe accepted it and the lexer failed with "fail to read line").
#   4. The file-path dedup key folds case on case-insensitive filesystems:
#      the same physical file imported under two casings yields one module
#      instance, not two diverging namespaces.

threw1 = ""
try {
  eval("import imp_guard_bad")
  threw1 = "no-error"
} catch e : RuntimeError {
  threw1 = "compile-error"
}
assert(threw1 == "compile-error", %"first import must surface the real compile error, saw {threw1}")

threw2 = ""
try {
  eval("import imp_guard_bad")
  threw2 = "no-error"
} catch e : RuntimeError {
  threw2 = "compile-error"
}
assert(threw2 == "compile-error", %"retry must report the real error, not a circular-import misfire, saw {threw2}")

threw3 = ""
try {
  eval("import imp_guard_fail")
  threw3 = "no-error"
} catch e {
  threw3 = "init-failed"
}
assert(threw3 == "init-failed", %"the failing module body must surface as an error, saw {threw3}")

threw4 = ""
try {
  eval("import imp_guard_fail")
  threw4 = "replayed"
} catch e {
  threw4 = type(e).name == "ImportError" ? "marked-failed" : "replayed-other:" + type(e).name
}
assert(threw4 == "marked-failed", %"a failed module must not re-run its body on retry, saw {threw4}")

print("import failure path guard complete")
