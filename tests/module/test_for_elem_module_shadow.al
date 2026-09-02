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
import modules/_shadow_dep

_cfg = _shadow_dep.SlashConfig()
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

<: "PASS: for-loop element does not shadow imported module after loop\n"
