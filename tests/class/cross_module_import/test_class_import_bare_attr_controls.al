#!al
# Controls: imported-class constructions that DO provide the bare attribute
# must keep working through every form -- keyword, positional, alias and
# namespace.
import class_import_bare_lib.MBare as MBare
import class_import_bare_lib

b1 = MBare(required="kw")
assert(b1.required == "kw", "alias kw provides bare attr")

b2 = MBare("pos")
assert(b2.required == "pos", "alias positional provides bare attr")

b3 = class_import_bare_lib.MBare(required="ns-kw")
assert(b3.required == "ns-kw", "namespace kw provides bare attr")

b4 = class_import_bare_lib.MBare("ns-pos")
assert(b4.required == "ns-pos", "namespace positional provides bare attr")

<: "imported-class bare-attribute controls passed\n"
