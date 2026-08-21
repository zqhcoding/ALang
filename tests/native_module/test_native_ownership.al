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

# ---- CallFunction retainer-set semantics regressions ----
# After the GC/RC ownership fix, ApiCallFunction registers the result in a
# thread-local retainer set (GC trace root) WITHOUT adding a GcRef. The
# caller-owned ref comes from ConvertVmSlotToLangSlot. This makes:
#   - RetainObject a no-op on CallFunction results
#   - ReleaseObject release the caller-owned ref
# These tests verify both behaviors under GC pressure.

# Helper: an A-Lang function returning an object with .value = 42.
function makeObj42() {
    return testNativeMod.make_obj_42()
}

# Test A: CallFunction result must survive GC churn without RetainObject.
# The retainer set's GC trace protection is the only thing keeping the
# object alive (its only ref is the caller-owned ref from the LangSlot,
# which doesn't help against SweepPhase for non-string/bytes objects).
for i : range(50) {
    v = testNativeMod.call_and_churn(makeObj42)
    assert(v == 42, "call_and_churn: result survived GC churn iter=" + str(i))
}
<: "OK: call_and_churn x50 (retainer protects across GC sweeps)\n"

# Test B: RetainObject (no-op) + ReleaseObject (release caller-owned ref).
# Verifies the no-op + release pattern is balanced: no crash, no premature
# free, no leak. After ReleaseObject, the native code must not touch the
# object pointer — the test verifies by simply checking the return code.
for i : range(50) {
    ok = testNativeMod.call_retain_release(makeObj42)
    assert(ok == 1, "call_retain_release: no-op+release pattern iter=" + str(i))
}
<: "OK: call_retain_release x50 (no-op+release pattern balanced)\n"

# Test C: Combined — CallFunction + RetainObject (no-op) + GC churn +
# verify attr intact + ReleaseObject. Stresses both behaviors together
# under ALANG_GC_THRESHOLD (when set via .env, every alloc fires Collect).
for i : range(50) {
    ok = testNativeMod.call_make_churn_release(makeObj42, 30)
    assert(ok == 1, "call_make_churn_release: combined pattern iter=" + str(i))
}
<: "OK: call_make_churn_release x50 (combined retainer+retain/release)\n"

<: "Native ownership regressions passed"
