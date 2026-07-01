# Test: class method body resolves module-level import binding
# when class is instantiated from a different module.
#
# This validates that import bindings (e.g., `import fs`) used inside
# class method bodies are correctly resolved when the class is created
# and its method is called from another module (cross-module scenario).

import class_import_method_jit_lib as lib

c = lib.C()
result = c.F()
assert(result == true, "class method should resolve import fs.exists() cross-module")
<: "result: " + str(result)
