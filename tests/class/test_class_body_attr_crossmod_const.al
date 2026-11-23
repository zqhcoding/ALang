#!al
# Repro: a class-body attribute initialized from a CROSS-MODULE
# member-access expression fails the instantiation-site initializer check.
#
# Intended: `cap = lib.CAP` declares the attribute `cap` with the
# initializer referencing a foreign constant; instantiating Holder must
# evaluate the initializer and expose caps == 7. The member access is an
# EXPRESSION inside the initializer, not an attribute declaration -- the
# compiler must not register `CAP` (the access's last segment) as a class
# attribute, and the instantiation check ("initializer must provide value
# for attribute ...") must not fire for it.
#
# Observed (ALang build 2026-11-23, after commit 4bbccf123a2b786ce974cf5892b86bbd08b42f6e
# "evaluate cross-module inherited attr initializers in the declaring unit"):
#
#   [AL2001] repro.al:8:5: initializer must provide value for attribute
#   'CAP' (class 'Holder' has no default value)
#       h = Holder()
#
# The body-declared attribute name (`caps`) is accepted, but the member
# access's last segment (`CAP`) leaks into the class's required-attribute
# list, so the instantiation-site check rejects the class. Both shapes
# fail: a bare member access (`cap = lib.CAP`) and a list-wrapped one
# (`caps = [lib.CAP]` -- the shape FreeAccess's capability-gate test uses
# for `requiredCaps = [capsmod.CAP_ALPHA]`). The same shapes passed on the
# 2026-11-20 build, so this is a regression of the cross-module
# attr-initializer change, not a pre-existing rule.
#
# Expected: both shapes instantiate and read back the constant.

import class_body_attr_crossmod_const_lib as lib

class Direct {
    cap = lib.CAP
}

class Wrapped {
    caps = [lib.CAP]
}

d = Direct()
assert(d.cap == 7, %"direct member-access initializer must read the constant, got {d.cap}")

w = Wrapped()
assert(w.caps[0] == 7, %"list-wrapped member-access initializer must read the constant, got {w.caps[0]}")

<: "PASS: body-declared cross-module constant initializers pinned"
