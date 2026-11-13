#!al

# SPEC 10.8.2 bytes operations: self-referential reassignment where the
# assignment target is also the left operand (`buf = buf + chunk` and the
# compound `buf += chunk`) must evaluate the right-hand side with the
# target's current bytes value intact and assign the result. Guard for
# reviews/issues/issue_284: the fused ArithLocal add dispatch (slice hot
# path and fused.cc) missed the bytes+bytes branch, so the self-assignment
# shape threw "unsupported types for binary operation[+]" while the
# fresh-target form on the very same values worked. The audit also aligned
# the const-fused family (IncLocal) and the eval()-context mixed-add branch.

buf = b"\x8a\x02"
chunk = b"xy"

# fresh-target concat on the same pair: the baseline that must keep working
c = buf + chunk
assert(c == b"\x8a\x02xy", "fresh-target bytes concat")

# self-referential reassignment: the failing shape
buf = buf + chunk
assert(buf == b"\x8a\x02xy",
       %"self-reassign bytes concat: got len={buf.len} hex={buf.hex()}")

# compound form accumulates the same way
buf += chunk
assert(buf == b"\x8a\x02xyxy", "compound bytes concat")

# str self-concat stays intact (the staging path must not regress it)
s = "a"
s = s + "b"
assert(s == "ab", "str self-reassign concat")

# bytes literal RHS hits the const-fused IncLocal path, not ArithAddLocal:
# same SPEC contract, previously "IncLocal only supports int, float or
# string" TypeError
acc = b"\x8a\x02"
acc += b"xy"
acc += b""
assert(acc == b"\x8a\x02xy", %"const-rhs compound bytes concat: got {acc.hex()}")

# list += bytes element: stack `lst = lst + b"xy"` accepted any element,
# the fused const-append path must accept the same shapes
lst = [1]
lst += b"xy"
assert(lst.len == 2 && lst[1] == b"xy", "list compound append of bytes const")
chunkLocal = b"z"
lst += chunkLocal
assert(lst.len == 3 && lst[2] == b"z", "list compound append of bytes local")

# eval() executes through the secondary dispatch loop (fused.cc
# InstArithAddLocal): the self-referential bytes shape must hold there too
eval("bufE = b\"ab\"\nchunkE = b\"cd\"\nbufE = bufE + chunkE\nassert(bufE == b\"abcd\", \"eval bytes self-reassign\")\nassert(bufE.len == 4, \"eval bytes self-reassign len\")")

# and the eval()-context mixed str+non-str add must reject like the main
# path (SPEC 4.2: no implicit concatenation; 4.6.1: += is sugar for +)
evalMsg = ""
try {
    eval("sE = \"a\"\ntE = 1\nsE += tE")
} catch e {
    evalMsg = %"{e}"
}
assert(evalMsg.contains("cannot be added"),
       "eval mixed str+=int must reject, got: " + evalMsg)

# JIT: a hot loop of bytes self-add records a trace, aborts at the
# non-int/float ArithAddLocal (arith_local.3) and side-exits into the hot
# path fixed here - the result must stay byte-faithful
jitAcc = b""
jitChunk = b"ab"
for i : range(2000) {
    jitAcc = jitAcc + jitChunk
}
assert(jitAcc.len == 4000, "jit-loop bytes self-add length")
head = jitAcc[0:6]
assert(head == b"ababab", "jit-loop bytes self-add content")

print("test_bytes_self_concat: all assertions passed")
