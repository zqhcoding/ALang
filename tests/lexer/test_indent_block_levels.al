#!al
# Guard: colon-indent block closes. A dedent closes EVERY open level wider
# than the line's indent - the old single-pop left a two-level dedent's
# statement attached one block too deep (observed as a NameError when the
# statement landed in the inner function and the outer one read it).
# After closing, the remaining stack top must equal the line's indent: a
# width between two open levels is a diagnostic, not a silent mis-attach.

function outer():
  function inner():
    function deepest():
      d = 1
  m2 = 22
  return m2
assert(outer() == 22, %"two-level dedent statement must land in outer, saw {outer()}")

function outer2():
  a = 10
  function inner2():
    b = 20
    return b
  y = 2
  assert(a == 10 && y == 2, "outer locals stay in outer")
  assert(inner2() == 20, "inner locals stay in inner")
  return a + y
assert(outer2() == 12, "single-level closes keep their attribution")

print("indent block levels guard complete")
