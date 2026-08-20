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

<: "Native ownership regressions passed"
