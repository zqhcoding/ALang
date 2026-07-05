sideEffect = false

function SetSideEffect() {
    sideEffect = true
    return true
}

# && short-circuit: false && ... does not evaluate RHS
result = false && SetSideEffect()
assert(result == false)
assert(sideEffect == false)

# || short-circuit: true || ... does not evaluate RHS
result = true || SetSideEffect()
assert(result == true)
assert(sideEffect == false)

<: "PASS: §4.5.4 short-circuit evaluation\n"
