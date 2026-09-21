# Bug repro driver for class_inherit_module_fn_lib.al: a subclass instance
# executing an inherited method must resolve module-qualified function calls
# in that method through the defining module's imports.
#
# Observed: the third call aborts with
#   AttributeError: class '.../cross_module_import/P' has no method 'getEnv'
# Controls 1 and 2 (parent instances, before and after the subclass
# definition) pass, isolating the failure to the subclass receiver path.

import class_inherit_module_fn_lib.P as P

# Control 1: parent instance before any subclass exists.
assert(P().F(), "parent instance runs os.getEnv through module imports")

# Trigger: subclass of the imported parent defined in this module.
class C(P) {}

# Control 2: parent instance after the subclass definition still works.
assert(P().F(), "parent instance unaffected by subclass definition")

# Trigger: the subclass instance runs the inherited method.
c = C()
assert(c.F(), "subclass instance keeps parent module namespace")

<: "All cross-module inherited-method module-call cases passed\n"
