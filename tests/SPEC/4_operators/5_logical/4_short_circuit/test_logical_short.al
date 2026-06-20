sideEffect = false

function setSideEffect() {
    sideEffect = true
    return true
}

# && short-circuit: false && ... does not evaluate RHS
result = false && setSideEffect()
assert(result == false)
assert(sideEffect == false)

# || short-circuit: true || ... does not evaluate RHS
result = true || setSideEffect()
assert(result == true)
assert(sideEffect == false)

<: "PASS: §4.5.4 short-circuit evaluation\n"
