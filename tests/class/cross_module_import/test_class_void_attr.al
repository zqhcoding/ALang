# Test: void as class attribute default should be accessible.
#
# Previously (Bug): void values were filtered out in InstLoadAttr, causing
# "object has no attribute 'cache'" error. Fixed: void attrs are returned
# as void when hierarchy search also finds nothing.

class VoidAttrClass {
    cache = void

    method Get() {
        if cache != void {
            return cache
        }
        cache = {"loaded": true}
        return cache
    }
}

v = VoidAttrClass()
r = v.Get()
assert(r["loaded"] == true, "void attr default should allow lazy init")
<: "PASS: void attribute default works — lazy init result: " + str(r)
