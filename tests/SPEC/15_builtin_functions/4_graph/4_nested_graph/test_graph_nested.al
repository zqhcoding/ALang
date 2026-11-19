#!al
# SPEC 15.4.4: nested graph - rejected at compile time (guiding error);
# the top-level promotion is the documented workaround. The rejection face
# is a fatal compile error, so the nested shapes run as subprocesses.
import os
import sys

if sys.platform == "windows" {
    ALBIN = os.getEnv("AL_BIN", "output\\bin\\al.exe")
} else {
    ALBIN = os.getEnv("AL_BIN", "output/bin/al")
}

function RunSnippet(src) {
    return os.popen("\"" + ALBIN + "\" --code " + "\"" + src + "\"" + " 2>&1", "r")
}

# Nested definition: compile-time rejection.
out = RunSnippet("graph outer(x) { graph inner(y) { return y * 2 } return inner(x) }")
assert(out.contains("nested graph definitions are not supported"), "nested definition must be rejected, got:\n" + out)

# Graph-to-graph call: compile-time rejection.
out = RunSnippet("graph inner(y) { return y * 2 } graph outer(x) { return inner(x) }")
assert(out.contains("from inside another graph is not supported"), "nested call must be rejected, got:\n" + out)

# Documented workaround: top-level promotion compiles (the graph then
# either runs in RUN_TENSOR builds or hits the runtime gate error).
out = RunSnippet("graph inner(y) { return y * 2 } graph outer(x) { return inner(x) } print(outer(5))")
assert(out.contains("tensor graph runtime is disabled") || out.contains("5"),
       "top-level promotion compiles, got:\n" + out)

<: "PASS: §15.4.4 nested graph\n"
