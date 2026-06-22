# Module with class that uses imported module inside method body.
# When called via same-module wrapper, os.getEnv works correctly.
# When called via cross-module import, os resolves as class instance (bug).

import os

class MyClass {
    val = 0
    method Run() {
        home = os.getEnv("HOME")
        return home
    }
}

_inst = MyClass()

function GetHome() {
    extern _inst
    return _inst.Run()
}
