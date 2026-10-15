# Module fixture for the string-constant cache UAF repro: a class whose
# construction path converts string constants (field defaults and literals
# built inside methods) out of the module's constant pool.

class Widget {
    tag = "widget-default-tag"
    name = "widget-default-name"

    function Describe() {
        return "Widget<" + tag + "," + name + ">"
    }

    function MakeLabel(prefix) {
        d = {"kind": "label", "owner": tag, "prefix": prefix}
        return d["prefix"] + ":" + d["owner"]
    }
}

function MakeWidget() {
    return Widget()
}
