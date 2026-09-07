#!al
# TryRunRecursiveAddSub fast path (vm.cc): shape-matched 1-arg recursive
# add/sub functions run natively; their int64 arithmetic must wrap EXACTLY
# like the interpreter paths (the vm.h AddWrap64/SubWrap64 contract).
#
# Scenario coverage:
#   - plain fib shape: fast path vs interpreter parity (fib(30) == 832040)
#   - int64 overflow in BOTH directions. A plain fib's value grows with its
#     call count, so it can never reach the int64 extremes in feasible time;
#     huge-magnitude base values make the sum overflow within a handful of
#     calls instead.
#   - every fast-path shape has a "slow twin" (one extra statement breaks the
#     5-instruction shape match, forcing the interpreter path); both must
#     agree bit-for-bit.
#
# On toolchains where signed overflow wraps in practice (x86-64 gcc/clang)
# these asserts hold even without the AddWrap64 fix; they lock the contract
# and would catch a future compiler/flag change. The UB itself and the
# non-terminating-shape (delta <= 0) rejection are covered by
# tests/ut/recursive_addsub.

function fibFast(n) {
    if n <= 1 { return n }
    return fibFast(n - 1) + fibFast(n - 2)
}
function fibSlow(n) {
    if n <= 1 { return n }
    pad = 0
    return fibSlow(n - 1) + fibSlow(n - 2)
}

assert(fibFast(30) == 832040)
assert(fibSlow(30) == 832040)
<: "PASS: fib shape parity (fast path vs interpreter)"

# Overflow, positive direction: base = 9e18.
#   f(base+1) = base + (base-1) = 17999999999999999999 -> wraps to -446744073709551617
#   f(base+2) = f(base+1) + base                       -> 8553255926290448383
function upFast(n) {
    if n <= 9000000000000000000 { return n }
    return upFast(n - 1) + upFast(n - 2)
}
function upSlow(n) {
    if n <= 9000000000000000000 { return n }
    pad = 0
    return upSlow(n - 1) + upSlow(n - 2)
}

assert(upFast(9000000000000000001) == -446744073709551617)
assert(upFast(9000000000000000002) == 8553255926290448383)
assert(upSlow(9000000000000000002) == 8553255926290448383)
assert(upFast(9000000000000000002) == upSlow(9000000000000000002))
<: "PASS: int64 positive-overflow wrap parity"

# Overflow, negative direction: base = -9e18.
#   f(base+1) = base + (base-1) = -18000000000000000001 -> wraps to 446744073709551615
#   f(base+2) = f(base+1) + base                        -> -8553255926290448385
function downFast(n) {
    if n <= -9000000000000000000 { return n }
    return downFast(n - 1) + downFast(n - 2)
}
function downSlow(n) {
    if n <= -9000000000000000000 { return n }
    pad = 0
    return downSlow(n - 1) + downSlow(n - 2)
}

assert(downFast(-8999999999999999999) == 446744073709551615)
assert(downFast(-8999999999999999998) == -8553255926290448385)
assert(downSlow(-8999999999999999998) == -8553255926290448385)
assert(downFast(-8999999999999999998) == downSlow(-8999999999999999998))
<: "PASS: int64 negative-overflow wrap parity"
