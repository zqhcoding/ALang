# Test: module-level class with bare name attribute read/write in methods
#
# Bug: in module-level class methods, bare name read of declared class attr
# causes "variable used before initialization" error, even after bare name
# assignment.

class TestModuleClass {
    val = 0

    method Set(v) {
        val = v
    }

    method Get() {
        return val
    }
}

tc = TestModuleClass()
tc.Set(42)
r = tc.Get()
assert(r == 42, "module-level class bare name read should work, got " + str(r))

<: "PASS: module-level class bare name read"
