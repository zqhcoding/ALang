#!al
# Fixture module for the module-name/attribute-name collision scope guard.
# The class attribute `style` deliberately shares its name with this module.

class Obj {
    style = ""
}

class BorderSpec {
    style = ""
    top = true
    bottom = true
}

function helper(n) {
    return n * 2
}
