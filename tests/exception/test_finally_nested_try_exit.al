#!al
# Guard: exit statements compile correctly when a finally body itself
# contains a try. The compiler inlines finally bodies while leaving each
# enclosing try layer, so a nested try inside the finally grows the layer
# stack during the walk; the walk must stay valid (this shape aborted the
# compiler with a heap-use-after-free before the index-walk fix). Every exit
# form keeps its semantics: return delivers the value after the finally
# runs, break and continue still target the enclosing loop and run the
# finally once per crossed layer.
function ReturnWithNestedFinallyTry() {
    try {
        return "body"
    } finally {
        try {
            recover(1)
        } catch e {
        }
    }
}
assert(ReturnWithNestedFinallyTry() == "body", "return must deliver the value after the nested-finally copy")

function BreakContinueWithNestedFinallyTry() {
    out = ""
    for i : range(3) {
        try {
            if i == 1 {
                continue
            }
            if i == 2 {
                break
            }
            out += str(i)
        } finally {
            try {
                out += "f"
            } catch e {
            }
        }
    }
    return out
}
assert(BreakContinueWithNestedFinallyTry() == "0fff", "break/continue must run the nested-finally copy per crossed layer")

<: "test_finally_nested_try_exit: PASS"
