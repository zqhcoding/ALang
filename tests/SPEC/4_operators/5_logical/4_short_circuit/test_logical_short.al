sideEffect = false

function SetSideEffect() {
    sideEffect = true
    return true
}

# && short-circuit: false && ... does not evaluate RHS
result = false && SetSideEffect()
assert(!result)
assert(!sideEffect)

# || short-circuit: true || ... does not evaluate RHS
result = true || SetSideEffect()
assert(result)
assert(!sideEffect)

<: "PASS: short-circuit evaluation\n"
