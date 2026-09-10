#!al
# Guard: ALang function-recursion depth limit. With
# AL_RECURSION_LIMIT=200 (pinned in .env), recursing to depth 500 must die
# with a clean runtime error -- not an undiagnosed memory-exhaustion abort.

function f(n) {
    if n <= 0 { return 0 }
    return 1 + f(n - 1)
}
<: f(500)
<: "unreachable"
