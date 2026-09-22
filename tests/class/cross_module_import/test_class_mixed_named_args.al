#!al
# Cross-module initializer form detection: the imported-class construction
# call accepts a `name=value` pair in ANY argument position (mixed
# positional + named, runtime kw path), while a class-construction call in
# a later argument position (B(7, 8, Inner(), "owner")) stays a plain
# positional value and is never mistaken for the legacy name(list) sugar.
#
# Regression shape: deciding the form from the first argument alone made
# `Box(42, tag="x")` fall into the sequential path, where the trailing kw
# pair is rejected as a standalone expression.

import class_mixed_named_lib as lib
import class_mixed_named_lib.Box as Box
import class_mixed_named_lib.Inner as Inner

# --- positional only ---
b1 = lib.Box(42)
assert(b1.value == 42, "ns positional: value")
assert(b1.tag == "d", "ns positional: tag default")
assert(b1.extra == 0, "ns positional: extra default")
assert(b1.owner == "", "ns positional: owner default")

# --- named only, order free ---
b2 = lib.Box(value=99)
assert(b2.value == 99, "ns named: value")
b2b = lib.Box(tag="t", value=1)
assert(b2b.value == 1 && b2b.tag == "t", "ns named: order free")

# --- mixed positional + named (the regression shape) ---
b3 = lib.Box(42, tag="x")
assert(b3.value == 42, "ns mixed: positional value")
assert(b3.tag == "x", "ns mixed: named tag")
assert(b3.extra == 0 && b3.owner == "", "ns mixed: rest default")

b3b = Box(42, tag="x")
assert(b3b.value == 42 && b3b.tag == "x", "symbol-import mixed")

b3c = lib.Box(7, 8, owner="o")
assert(b3c.value == 7 && b3c.tag == 8, "ns mixed multi-positional: order binding")
assert(b3c.owner == "o", "ns mixed multi-positional: named owner")
assert(b3c.extra == 0, "ns mixed multi-positional: gap default")

# --- class-construction call in a later argument position stays positional ---
inner = Inner()
b4 = lib.Box(7, 8, inner, "o")
assert(b4.value == 7 && b4.tag == 8, "nested pre-built: order binding")
assert(b4.extra == inner, "nested pre-built: object identity")
assert(b4.owner == "o", "nested pre-built: owner")

b5 = lib.Box(7, 8, lib.Inner(), "o2")
assert(b5.value == 7 && b5.tag == 8, "ns nested inline: order binding")
assert(b5.extra.a == 0, "ns nested inline: constructed Inner")
assert(b5.owner == "o2", "ns nested inline: owner")

b6 = Box(7, 8, Inner(), "o3")
assert(b6.value == 7 && b6.tag == 8, "symbol-import nested inline: order binding")
assert(b6.extra.a == 0, "symbol-import nested inline: constructed Inner")
assert(b6.owner == "o3", "symbol-import nested inline: owner")

<: "All cross-module initializer form tests passed."
