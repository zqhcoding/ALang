# Library for the member-access-initializer guards: the class body declares
# attributes whose initializers are member-access expressions into an
# imported namespace (bare and list-wrapped). Compiling those initializers
# registers the access's last segment (CAP) in the class symbol pool as a
# LoadAttr operand; it is not an attribute and must stay out of the
# required-attribute tables the construction sites validate against.
import class_attr_init_member_access_const as cmod

class Gate {
    cap = cmod.CAP
    caps = [cmod.CAP]
}
