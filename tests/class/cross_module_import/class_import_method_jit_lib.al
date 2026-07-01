# Companion library for test_class_import_method_jit.al
# Defines a class that uses an import binding inside a method body.

import fs

class C {
    method F() {
        return fs.exists("/")
    }
}
