#!al
# os environment mutation edges: overwrite semantics, empty values, empty
# names (ValueError), unset of an absent name, and read-back through getEnv
# including the default-value form. The changes are process-local (children
# spawned later inherit them, which the last case pins).
import os
import sys

VAR = "ALANG_ENV_EDGES_XYZ"

# 1) Set creates, overwrite replaces, read-back agrees.
os.setEnv(VAR, "v1")
assert(os.getEnv(VAR) == "v1", "setEnv must create")
os.setEnv(VAR, "v2")
assert(os.getEnv(VAR) == "v2", "setEnv must overwrite")

# 2) Empty value is a valid value, distinct from absence.
os.setEnv(VAR, "")
assert(os.getEnv(VAR) == "", "an empty value reads back as the empty string")
assert(os.getEnv(VAR, "fallback") == "", "the default form must not replace an existing empty value")

# 3) The default-value form answers for an absent variable.
assert(os.getEnv("ALANG_ENV_EDGES_ABSENT_XYZ", "fallback") == "fallback", "absent + default reads the default")
assert(os.getEnv("ALANG_ENV_EDGES_ABSENT_XYZ") == void, "absent without default reads void")

# 4) Empty variable names are rejected on both mutators.
threw = false
try {
  os.setEnv("", "x")
} catch e : ValueError {
  threw = true
}
assert(threw, "setEnv with an empty name must throw ValueError")
threw = false
try {
  os.unsetEnv("")
} catch e : ValueError {
  threw = true
}
assert(threw, "unsetEnv with an empty name must throw ValueError")

# 5) Unset removes; unsetting an absent name is a no-op success.
os.unsetEnv(VAR)
assert(os.getEnv(VAR) == void, "after unset the variable is absent")
os.unsetEnv(VAR)
os.unsetEnv("ALANG_ENV_EDGES_ABSENT_XYZ")

# 6) A later child inherits the mutation (the change is process-wide).
# The expansion syntax is the shell's: %VAR% on the Windows console.
os.setEnv("ALANG_ENV_EDGES_CHILD", "inherited")
inheritCmd = sys.platform == "windows" ? "echo V=%ALANG_ENV_EDGES_CHILD%" : "echo V=$ALANG_ENV_EDGES_CHILD"
r = os.popen(inheritCmd)
assert(r.find("V=inherited") >= 0, %"the spawned child must inherit the value, got: {r}")
os.unsetEnv("ALANG_ENV_EDGES_CHILD")

<: "PASS: os env edges"
