# Regression tests for native slot ownership and closure lifetime.
import testNativeMod

# A native function returning its byte argument must not free the buffer twice.
payload = b"native-bytes"
for i : range(100) {
    returned = testNativeMod.return_bytes(payload)
    assert(returned == payload)
}

# The native module must retain the closure's CallableExt and its upvalues.
function makeSavedClosure(value) {
    function getValue() {
        return value
    }
    return getValue
}

testNativeMod.save_func(makeSavedClosure("captured-value"))
for i : range(200) {
    churn = [i, i + 1, i + 2]
}
assert(testNativeMod.call_saved() == "captured-value")

# ---- Call borrow-model regressions ----
# A Call result is a call-scope borrow: the handout pin releases with the
# call-end sweep, and its trace protection keeps the result alive across GC
# sweeps inside the call. Retain/Release add and drop real module-owned
# references for values the module keeps longer. These tests verify both
# behaviors under GC pressure.

# Helper: an ALang function returning an object with .value = 42.
function makeObj42() {
    return testNativeMod.make_obj_42()
}

# Test A: a Call result must survive GC churn without Retain. The
# call-scope borrow's trace protection is the only thing keeping the
# object alive (its refcount alone does not protect non-string/bytes
# objects during SweepPhase).
for i : range(50) {
    v = testNativeMod.call_and_churn(makeObj42)
    assert(v == 42, "call_and_churn: result survived GC churn iter=" + str(i))
}
<: "OK: call_and_churn x50 (call-scope borrow protects across GC sweeps)\n"

# Test B: Retain + Release balanced. Retain takes a real module-owned
# reference and Release drops it: no crash, no premature free, no leak.
# After Release, the native code must not touch the object pointer --
# the test verifies by simply checking the return code.
for i : range(50) {
    ok = testNativeMod.call_retain_release(makeObj42)
    assert(ok == 1, "call_retain_release: no-op+release pattern iter=" + str(i))
}
<: "OK: call_retain_release x50 (retain/release pattern balanced)\n"

# Test C: Combined -- Call + Retain + GC churn + verify attr intact +
# Release. Stresses both behaviors together
# under AL_GC_THRESHOLD (when set via .env, every alloc fires Collect).
for i : range(50) {
    ok = testNativeMod.call_make_churn_release(makeObj42, 30)
    assert(ok == 1, "call_make_churn_release: combined pattern iter=" + str(i))
}
<: "OK: call_make_churn_release x50 (combined borrow+retain/release)\n"

<: "Native ownership regressions passed"
