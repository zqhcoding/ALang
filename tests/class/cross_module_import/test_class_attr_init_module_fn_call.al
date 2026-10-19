# Bug repro: a class field initializer that calls a function imported from
# a local module aborts compilation with an internal check failure instead
# of producing code (or a proper diagnostic).
#
# Observed (deployed binary, compiling this file with a cold .alc):
#   ERROR [load_store.cc:290 InstStoreLocal] 'offset >= 0 &&
#   static_cast<size_t>(offset) < LocalSyms().size()' is not true. check fail.
#   Exit code 1, no file/line context, nothing executes.
#
# Both import shapes trigger it:
#   - module alias:   import class_attr_init_module_fn_lib as F; F.LibRoot()
#   - symbol alias:   import class_attr_init_module_fn_lib.LibRoot as LibRoot
# Controls that PASS under the same compiler:
#   - the same initializer calling os.getEnv (stdlib module) compiles and runs
#   - the same local-module call inside a method body works everywhere
#   - literal-only initializers with a following module-fn-calling method work
#
# Expected: a field initializer is an ordinary per-instance expression
# (SPEC 7.2 attribute initializers); a module-qualified function call in one
# must resolve through the importing module's namespace exactly like the
# same call in a method body (SPEC 12.1.10). If some initializer expression
# class is meant to be restricted, the compiler must reject it with a
# positioned diagnostic, never an internal assertion.

import class_attr_init_module_fn_lib.LibRoot as LibRoot

class C {
    root = LibRoot() + "/.config"

    function Root() {
        return root
    }
}

c = C()
assert(c.Root() == "/home/lib/.config", "method reads the initialized attribute")
assert(c.root == "/home/lib/.config", "attribute holds the initializer value")

# Second shape: module alias (import ... as F; F.LibRoot()).
import class_attr_init_module_fn_lib as F

class C2 {
    root = F.LibRoot() + "/.config"

    function Root() {
        return root
    }
}

c2 = C2()
assert(c2.Root() == "/home/lib/.config", "module-alias initializer feeds the method read")
assert(c2.root == "/home/lib/.config", "module-alias initializer stores the attribute")

<: "field initializer module-fn call case passed\n"
