# Guard: an imported class whose body declares member-access initializers
# must construct cleanly with zero, positional, and overridden arguments.
# The access's last segment (CAP) must not leak into the imported-class
# required-attribute table ("initializer must provide value for attribute
# 'CAP'"); both initializer forms evaluate under the lib unit's import.
import class_attr_init_member_access_lib.Gate as Gate

g = Gate()
assert(g.cap == 7, "bare member-access initializer expected 7, got " + str(g.cap))
assert(g.caps[0] == 7, "list-wrapped member-access initializer expected 7, got " + str(g.caps[0]))

g2 = Gate(5)
assert(g2.cap == 5, "positional override expected cap 5, got " + str(g2.cap))
assert(g2.caps[0] == 7, "positional construction must keep the list default 7, got " + str(g2.caps[0]))

<: "imported-class member-access attribute initializers ok"
