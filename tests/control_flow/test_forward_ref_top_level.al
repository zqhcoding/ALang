#!al
# Positive pins: top-level forward reference.
# - calling a function before its definition at module top level raises a
#   catchable NameError (module statements run in order)
# - after the definition executes, the function works normally

caught = false
try {
    r = Later(3)
    print("unreachable: " + str(r))
} catch e {
    caught = true
    assert(type(e).name == "NameError", "early call must raise NameError, got " + type(e).name)
    # prefix pin: the may-carry did-you-mean / guidance suffixes appended by
    # the diagnostics layer are DX additions, not part of the contract
    assert(e.message.startsWith("undefined module symbol 'Later'"), "NameError message, got: " + e.message)
}
assert(caught, "early call must raise a catchable NameError")

function Later(n) {
    return n * 2
}
assert(Later(4) == 8, "function works after its definition has executed")

# same for module-level variables
caught2 = false
try {
    x = notYetDefined
    print("unreachable 2")
} catch e2 {
    caught2 = true
    assert(type(e2).name == "NameError", "early variable read must raise NameError")
}
assert(caught2, "early variable read must raise a catchable NameError")

notYetDefined = 5
assert(notYetDefined == 5, "variable works after assignment")

<: "PASS: forward reference"
