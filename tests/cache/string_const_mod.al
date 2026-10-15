# Module fixture for the string-constant cache UAF repro: a class whose
# construction path converts string/bytes constants (field defaults and
# literals built inside methods) out of the module's constant pool.
#
# The bytes defaults matter as much as the string ones: bytes constants are
# the type the deserialized-code stabilization leaves pointing into the
# cache-load vector's StableVector chunks (str/fstr are re-pointed into the
# VM intern pool), so a cache-hit import followed by any construction or
# bytes literal load reads freed memory.

class Widget {
    tag = "widget-default-tag"
    name = "widget-default-name"
    blob = b""
    magic = b"pk\x00\x03"

    function Describe() {
        return "Widget<" + tag + "," + name + ">"
    }

    function MakeLabel(prefix) {
        d = {"kind": "label", "owner": tag, "prefix": prefix}
        return d["prefix"] + ":" + d["owner"]
    }

    function Payload() {
        local = b"payload-bytes"
        return local.len
    }

    function MagicPrefix() {
        return magic.len
    }
}

function MakeWidget() {
    return Widget()
}
