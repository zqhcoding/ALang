# Bug reproduction: void as class attribute default value causes
# "object has no attribute" error when accessed inside class methods.
#
# Expected: class attributes initialized to void should be accessible
# as this.attr or bare name attr inside methods, returning void until
# assigned a real value.
# Actual: runtime error "object has no attribute 'cache'" — void values
# are not stored on the object, so accessing a void-initialized attribute
# fails as if the attribute doesn't exist.
#
# Workaround: use a non-void default (empty dict {}, 0, false, "") plus
# a separate boolean flag to track whether the attribute has been loaded.

class VoidAttrClass {
    # void as default — causes "object has no attribute" on access
    cache = void

    method Get() {
        # This line fails: "object has no attribute 'cache'"
        if cache != void {
            return cache
        }
        cache = {"loaded": true}
        return cache
    }
}

v = VoidAttrClass()
try {
    r = v.Get()
    <: "PASS: void attribute access works — result: " + str(r)
} catch e {
    <: "FAIL: void attribute access error: " + e
    <: "BUG: void as class attribute default is not stored on the object"
}

# Workaround demonstration: use empty dict + loaded flag
class WorkaroundClass {
    cache = {}
    loaded = false

    method Get() {
        if loaded { return cache }
        cache = {"loaded": true}
        loaded = true
        return cache
    }
}

w = WorkaroundClass()
r2 = w.Get()
assert(r2["loaded"] == true, "workaround should work")
<: "PASS: workaround (empty dict + loaded flag) works correctly"
