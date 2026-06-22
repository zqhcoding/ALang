# Test: class methods can access module-level constants and variables
# without needing `extern` declarations.

_C_RED = "red"
_C_BLUE = "blue"
_CMDS = [{"name": "help", "desc": "show help"}, {"name": "quit", "desc": "exit"}]

class ColorReader {
    method GetRed() {
        return _C_RED
    }
    method GetBlue() {
        return _C_BLUE
    }
    method GetCmdsCount() {
        return _CMDS.len
    }
    method GetCmdName(idx) {
        return _CMDS[idx]["name"]
    }
}

cr = ColorReader()
r = cr.GetRed()
assert(r == "red", "class method should read module-level _C_RED")

b = cr.GetBlue()
assert(b == "blue", "class method should read module-level _C_BLUE")

n = cr.GetCmdsCount()
assert(n == 2, "class method should read module-level _CMDS.len")

name = cr.GetCmdName(0)
assert(name == "help", "class method should read module-level _CMDS[0]['name']")

<: "All module-scope access tests passed."
