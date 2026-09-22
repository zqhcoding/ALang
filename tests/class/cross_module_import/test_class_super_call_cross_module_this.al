# Regression: cross-module parent method call binds this to the INSTANCE
#
# History: ParentName.Method() executed on a class imported from another
# module used to compile as a generic method dispatch on the class object,
# binding this inside the parent body to the CLASS instead of the calling
# instance; any this.attr access then threw
#   TypeError: expected object slot for LoadAttrImm, got: class
# Same-module parents bound this correctly, and this-free parent bodies
# (e.g. returning a constant) hid the bug.
#
# SPEC 7.9.4 (parent method call): this still points at the current object.
# Expected: Base.Touch() runs with this = the Sub instance, so Count()
# observes the incremented attribute.
import super_base.Base as Base

class Sub(Base) {
    function Hit() {
        return Base.Touch()
    }
}

s1 = Sub()
s1.Hit()
assert(s1.Count() == 1, "cross-module Base.Touch() must mutate the instance")
assert(s1.v == 1, "inherited attribute v must be visible on the instance")
print("cross-module super call this-binding OK")
