#!al
# A6: try/catch/finally bodies are scopes of their own. An assignment inside
# a try or catch body creates a binding owned by that body; reading it after
# the statement is a compile error unless the name was declared outside.
# catch variables are fresh per clause and shadow same-name outer bindings.

# Assigned only in the try body: the read after the try is a compile error
# under block scoping (the try body's binding died with it).
sawTryError = false
try {
    tryOnly = 1
    assert(tryOnly == 1, "in-body read works")
} catch e {
    sawTryError = true
}
assert(!sawTryError, "the body ran")

# Pre-declared outside: assignments inside the try and each catch body write
# through to the outer binding; both branches assigning keeps the read legal.
h
threw = false
try {
    h = "from-try"
} catch e {
    h = "from-catch"
}
assert(h == "from-try", "the try-body assignment reached the outer binding")

try {
    throw "boom"
} catch e {
    h = "recovered"
}
assert(h == "recovered", "the catch-body assignment reached the outer binding")

# The catch variable is a fresh binding per clause; it shadows an outer
# same-name binding for the clause and the outer binding keeps its value.
errName = "outer"
try {
    throw "inner"
} catch errName {
    assert(errName == "inner", "the catch variable carries the thrown value")
}
assert(errName == "outer", "the outer binding keeps its value after the catch")

# A bare-declared name assigned only in one catch body stays flagged: the
# read after the try must be a compile error. The compiler runs in the child
# process; this file itself stays runnable.
import fs
import time
import os
import sys

src = "g\ntry {\n    print(\"side\")\n} catch e {\n    g = 1\n}\nprint(g)\n"
tmpRoot = os.getEnv("TMPDIR")
if tmpRoot == void || tmpRoot == "" {
    tmpRoot = os.getEnv("TEMP")
    if tmpRoot == void || tmpRoot == "" {
        tmpRoot = "/tmp"
    }
}
childPath = tmpRoot + "/al_a6_child_" + str(time.timeMs()) + ".al"
fs.writeFile(childPath, src)
ALBIN = void
if sys.platform == "windows" {
    ALBIN = os.getEnv("AL_BIN", "output\\bin\\al.exe")
} else {
    ALBIN = os.getEnv("AL_BIN", "output/bin/al")
}
out = os.popen("\"" + ALBIN + "\" \"" + childPath + "\" 2>&1", "r")
fs.removeFile(childPath)
assert(out.contains("may be uninitialized"),
       "a read after a try whose body completed unassigned must be a compile error; output:\n" + out)

# Sound: a try body that ends in throw is exempt (a branch that never
# reaches the read does not take part), so the catch-only assignment is
# legal and the same shape compiles and runs.
src2 = "g\ntry {\n    throw \"x\"\n} catch e {\n    g = 1\n}\nprint(g)\n"
childPath2 = tmpRoot + "/al_a6_child2_" + str(time.timeMs()) + ".al"
fs.writeFile(childPath2, src2)
out2 = os.popen("\"" + ALBIN + "\" \"" + childPath2 + "\" 2>&1", "r")
fs.removeFile(childPath2)
assert(out2.contains("1"),
       "the throw-terminated try body is exempt; the catch-only assignment is sound; output:\n" + out2)

<: "PASS try block scope"
