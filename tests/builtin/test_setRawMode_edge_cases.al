# Edge-case tests for setRawMode() — covers scenarios beyond the basic test.
# Each case must exit 0; any failure terminates via assert.

# ── 1. Rapid toggle: many on/off cycles in quick succession ──
for i : range(100) {
    setRawMode(true)
    setRawMode(false)
}
print("rapid_toggle: OK")

# ── 2. Double-enable / double-disable (idempotent) ──
setRawMode(true)
setRawMode(true)  # re-apply, not a one-shot
setRawMode(false)
setRawMode(false)  # disable when already disabled
print("idempotent: OK")

# ── 3. Boolean expression as argument ──
r = setRawMode(1 == 1)  # true
assert(r == void)
r = setRawMode(1 > 2)  # false
assert(r == void)
print("bool_expr: OK")

# ── 4. Return type check via type() ──
setRawMode(true)
t = type(setRawMode(false))
assert(t.name == "void")
print("return_type: OK")

# ── 5. Exception safety: throw while raw mode is ON ──
# The terminal must be restored by atexit (or by the catch + explicit
# setRawMode(false)).
try {
    setRawMode(true)
    throw "boom"
} catch e {
    # Raw mode is still ON here — the throw did not auto-disable.
    # Explicitly restore before continuing.
    setRawMode(false)
    assert(e == "boom")
}
print("exception_safety: OK")

# ── 6. Two args — error ──
try {
    setRawMode(true, false)
    assert(false, "two args should throw")
} catch e {
    assert(true)
}
print("two_args: OK")

# ── 7. Float 0.0 / 1.0 — not bool, should throw ──
try {
    setRawMode(0.0)
    assert(false, "float should throw")
} catch e {
    assert(true)
}
try {
    setRawMode(1.0)
    assert(false, "float should throw")
} catch e {
    assert(true)
}
print("float_arg: OK")

# ── 8. List / dict / set as arg — should throw ──
try {
    setRawMode([true])
    assert(false, "list should throw")
} catch e {
    assert(true)
}
try {
    setRawMode({"k": true})
    assert(false, "dict should throw")
} catch e {
    assert(true)
}
print("container_arg: OK")

# ── 9. setRawMode(true) then readRaw with feedInput ──
# feedInput bypasses the terminal; raw mode should not interfere.
setRawMode(true)
feedInput("ABC")
r = readRaw(3)
setRawMode(false)
assert(type(r).name == "str")
assert(r == "ABC")
print("readRaw_in_raw: OK")

# ── 10. Toggle inside a function ──
function toggleRaw() {
    setRawMode(true)
    setRawMode(false)
    return "ok"
}
assert(toggleRaw() == "ok")
print("function_toggle: OK")

print("test_setRawMode_edge_cases: PASS")
