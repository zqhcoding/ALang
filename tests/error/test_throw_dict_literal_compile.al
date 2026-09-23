#!al
# Current-state pin (issue: throw {dict literal} misparse).
#
# SPEC 18.1.1 says throw accepts arbitrary values, so `throw {"k": 1}` should
# compile like `throw t` with a dict variable does. Today the parser treats a
# left brace after `throw` as the end of the bare-rethrow statement (the
# grammar reserves `throw }` for bare re-throw inside a catch body), the dict
# literal then parses as a block, and `"k": 1` inside it is misread as a
# type-annotated expression -> compile-time "invalid type annotation" error.
#
# This guard pins the current rejection so the drift is visible; it must be
# rewritten to assert successful execution once the grammar is fixed.
throw {"k": 1}
<: "unreachable"
