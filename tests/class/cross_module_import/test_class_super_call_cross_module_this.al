# Bug: cross-module parent method call binds `this` to the class object
#
# SPEC 7.9.4 (parent method call): "this still points at the current
# object" -- ParentName.Method() must implicitly pass the calling instance
# as this.
#
# When the parent class is imported from another module, the qualified
# call executes the right method body but `this` inside it is bound to the
# CLASS OBJECT instead of the instance. Any `this.attr` access then fails:
#
#   TypeError: expected object slot for LoadAttrImm, got: class
#       this.v += 1
#
# The same code with the parent class defined in the SAME module works
# (prints "s1 1"), so the misbinding is specific to cross-module parents.
# A this-free parent body (e.g. returning a constant) silently "works",
# which makes the bug latent rather than immediately visible.
#
# Expected: both cases print "s1 1" / "s2 1".

import super_base.Base as Base

class Sub(Base) {
    function Hit() {
        return Base.Touch()
    }
}

s1 = Sub()
s1.Hit()
print("s1 " + str(s1.Count()))
