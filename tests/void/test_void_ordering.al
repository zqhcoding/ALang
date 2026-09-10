#!al
# Stage 4: void ordering semantics (the only §18.2 corner not covered by
# the existing tests/void/ + SPEC suites) — ordering comparisons with void
# are always false, complementing the equality table.

x = void

# ordering: void never compares
assert(!(x < 1))
assert(!(x > 1))
assert(!(x <= 1))
assert(!(x >= 1))

# type descriptor of void
assert(type(x).name == "void")

# void is falsy, not void is true (existing suites cover; kept as one-line context)
assert(not void)

<: "void ordering PASS"
