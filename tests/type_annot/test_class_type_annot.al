#!al
# Regression guard: class names are not supported annotation
# types (SPEC §3.3.5 return annotations cover built-in type names only),
# but they are silently accepted on both the variable and return paths
# (exit 0, no checking happens at all).
#
# Desired: compile error — same "not a supported annotation type" guiding
# error as unknown names, listing the supported set.
class Circle {
  r = 1
}

function F() : Circle {
  return Circle()
}

c : Circle = Circle()
<: "unreachable"
