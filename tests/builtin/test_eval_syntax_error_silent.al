#!al
# Guard: eval() with a syntactically invalid program must surface a
# diagnostic, not silently yield void (SPEC 18.6 eval row declares a compile
# failure inside eval to be a FATAL compile diagnostic, not catchable).
#
# Current behavior: eval("1 +") returns void with NO error message and NO
# process failure -- the syntax error is swallowed entirely. Downstream code
# then proceeds with a void value where the program expected a computed
# result, turning an authoring mistake into far-away data-flow confusion.
#
# Expected after fix (either SPEC shape is acceptable): the compile failure is
# reported fatally, or it throws a catchable diagnostic. It must NOT return
# void silently.

v = eval("1 +")
assert(false, %"eval syntax error must not return silently, got type={type(v).name}")
<: "unreachable"
