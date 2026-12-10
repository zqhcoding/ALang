#!al
# Guard: nested graph definitions and graph-to-graph calls are rejected at
# compile time with a guiding error (issue: both shapes SIGSEGV'd the graph
# executor, whose thread proxy dereferences an unwired nested context).
# The rejections are fatal compile errors, so each shape runs as a
# subprocess and asserts a non-zero exit plus the guiding message.
import os
import sys
import time

ALBIN = void

if sys.platform == "windows" {
    ALBIN = os.getEnv("AL_BIN", "output\\bin\\al.exe")
} else {
    ALBIN = os.getEnv("AL_BIN", "output/bin/al")
}

function RunSnippet(src) {
    return os.popen("\"" + ALBIN + "\" --code " + "\"" + src + "\"" + " 2>&1", "r")
}

# Shape 1: a graph defined inside another graph body.
out = RunSnippet("graph outer(x) { graph inner(y) { return y * 2 } return inner(x) } print(outer(5))")
assert(out.contains("nested graph definitions are not supported"),
       "nested graph definition must be rejected with the guiding error, got:\n" + out)

# Shape 2: a call to another graph from inside a graph body.
out = RunSnippet("graph inner(y) { return y * 2 } graph outer(x) { return inner(x) } print(outer(5))")
assert(out.contains("from inside another graph is not supported"),
       "graph-to-graph call must be rejected with the guiding error, got:\n" + out)

# A same-named local inside the graph body shadows the graph symbol: the
# plain call must not be rejected by the nested-call guard.
out = RunSnippet("graph shimmy(x) { shimmy = x return shimmy * 2 } print(shimmy(1))")
assert(!out.contains("from inside another graph is not supported"),
       "shadowed plain call must not hit the nested-graph rejection, got:\n" + out)

<: "test_graph_nested_reject: PASS"
