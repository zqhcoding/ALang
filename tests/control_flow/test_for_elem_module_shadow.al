#!al
# Reproduction for agent/lama/test_alang_module_top_call_breaks_path.al
#
# Original symptom (lamA): any program importing a module that itself does
#     for path : globalPaths { ... }   # element named like the `path` module
#     writePath = path.toSlash(writePath)   # first path.<method> call after the loop
# failed at runtime with:
#     agent/_config.al:259:29: error: unknown string method 'toSlash'
# The report blamed underscore-prefixed module names + module-top-level calls,
# but the actual trigger is the for-loop element name shadowing the imported
# module for the REST of the function (sequential symbol resolution).
#
# Expected semantics (C-family range-for, as lamA code assumes):
#   - inside the loop body the element name resolves to the element value
#   - after the loop the name resolves to the imported module again
# Loop elements that are plain new variables keep their final value after the
# loop (tests/functions/test_loop_capture.al) - only imported module
# namespace names are restored.

# Original trigger shape: module-top-level call on an underscore-prefixed
# dependency module
import _for_elem_shadow_dep

_cfg = _for_elem_shadow_dep.SlashConfig()
assert(_cfg == "/home/u/.config/lama/lama.json", %"dep broken: {_cfg}")

import path

# Direct form in the entry file itself
function SlashAfterLoop() {
    found = void
    for path : ["a.json", "b.json"] {
        if found == void {
            found = path
        }
    }
    # Before the fix this hit the loop's last string value:
    # "error: unknown string method 'toSlash'"
    return path.toSlash("/home/u/.config/lama/lama.json")
}
assert(SlashAfterLoop() == "/home/u/.config/lama/lama.json", "post-loop module call broken")

# In-loop references still resolve to the element value
function CollectFirst() {
    first = void
    for path : ["p", "q"] {
        if first == void {
            first = path
        }
    }
    return first
}
assert(CollectFirst() == "p", "in-loop element value broken")

# Module binding remains usable at module level
assert(path.toSlash("/x/y") == "/x/y", "module binding clobbered")

# ---- Guard: T9 range(N) specialization path also restores the namespace ----
function RangeLoopAfter() {
    total = 0
    for path : range(3) {
        total = total + path
    }
    return [total, path.toSlash("/r")]
}
_r = RangeLoopAfter()
assert(_r[0] == 3, "range loop sum broken")
assert(_r[1] == "/r", "range path does not restore module namespace")

# ---- Guard: reversed iteration (~arr) restores the namespace ----
function ReversedAfterLoop() {
    revArr = ["z.json", "y.json"]
    seen = ""
    for path : ~revArr {
        seen = seen + path
    }
    return [seen, path.toSlash("/rev")]
}
_rv = ReversedAfterLoop()
assert(_rv[0] == "y.jsonz.json", "reversed loop order broken")
assert(_rv[1] == "/rev", "reversed loop does not restore module namespace")

# ---- Guard: nested loops reusing the same element name ----
function NestedSameName() {
    outerSeen = ""
    innerCount = 0
    for path : ["o1", "o2"] {
        outerSeen = outerSeen + path
        for path : ["i1", "i2"] {
            innerCount = innerCount + 1
        }
    }
    return [outerSeen, innerCount, path.toSlash("/nest")]
}
_nn = NestedSameName()
assert(_nn[0] == "o1o2", "outer loop element clobbered by nested loop")
assert(_nn[1] == 4, "nested loop iteration count broken")
assert(_nn[2] == "/nest", "nested loops do not restore module namespace")

# ---- Guard: aliased module namespace restored (import json as j) ----
import json as j
function AliasAfterLoop() {
    last = void
    for j : [{"n": 1}, {"n": 2}] {
        last = j
    }
    parsed = j.parse("{\"k\": 7}")
    return [last["n"], parsed["k"]]
}
_aj = AliasAfterLoop()
assert(_aj[0] == 2, "in-loop alias element value broken")
assert(_aj[1] == 7, "alias import does not restore module namespace")

# ---- Guard: closure capturing the element keeps its value (slot preserved) ----
function ClosureCaptureInLoop() {
    saved = void
    for path : ["c1", "c2", "c3"] {
        function GetPath() {
            return path
        }
        saved = GetPath
    }
    # The closure captured the element's frame slot; erasing the symbol name
    # after the loop must not break the captured value, while bare `path`
    # resolves back to the module.
    return [saved(), path.toSlash("/clo")]
}
_cc = ClosureCaptureInLoop()
assert(_cc[0] == "c3", "closure capture of loop element broken")
assert(_cc[1] == "/clo", "closure capture does not restore module namespace")

# ---- Guard: two consecutive same-name loops with break in between ----
function ConsecutiveLoops() {
    hits = 0
    for path : ["m1", "m2"] {
        hits = hits + 1
        break
    }
    first = path.toSlash("/g1")
    for path : ["n1"] {
        hits = hits + 10
    }
    second = path.toSlash("/g2")
    return [hits, first, second]
}
_cl = ConsecutiveLoops()
assert(_cl[0] == 11, "consecutive loops with break broken")
assert(_cl[1] == "/g1", "first loop does not restore module namespace")
assert(_cl[2] == "/g2", "second loop does not restore module namespace")

# ---- Guard (control): the loop element dies at loop exit; a closure built
# inside the loop still sees the binding of its iteration ----
function NormalVarRetained() {
    fns = []
    for x : [7, 8, 9] {
        fns.append(function() { return x })
    }
    out = []
    for fn : fns {
        out.append(fn())
    }
    return out
}
rv = NormalVarRetained()
assert(rv.len == 3 && rv[0] == 7 && rv[1] == 8 && rv[2] == 9,
       "per-iteration closure capture must hold, got " + str(rv))

# Known limitation: function-scope `import path` followed by `for path : ...`
# still shadows
# the module for the rest of the function: the imported symbol already exists
# in the scope, so the element reuses that binding and it is not erased after
# the loop (see commit 6f0d4dc3). Module-level imports (the common case, and
# the lamA trigger) are covered above.

<: "PASS: for-loop element does not shadow imported module after loop\n"
