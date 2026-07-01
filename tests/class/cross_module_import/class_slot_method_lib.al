# Library for class slot method call test
# Ensures ClassName.method() resolves imports correctly

import fs

class C {
    method F() {
        return fs.exists("/")
    }
    method G() {
        return fs.exists("/nonexistent")
    }
}
