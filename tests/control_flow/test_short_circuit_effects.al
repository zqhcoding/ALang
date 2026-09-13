#!al
# Positive pins: && and || short-circuit evaluation per SPEC 4.5.4/4.5.5.
# - RHS is not evaluated when the result is already determined
# - result values (impl: short-circuit yields a coerced bool, evaluated RHS
#   yields the operand itself -- value semantics currently unspecified in the
#   SPEC, pinned here as observed)
# - precedence: && binds tighter than ||

hits = 0
function Probe(v) {
    extern hits
    hits += 1
    return v
}

hits = 0
r1 = false && Probe(true)
assert(r1 == false, "false && x must short-circuit to false")
assert(hits == 0, "RHS of && must not evaluate when LHS is false, hits=" + str(hits))

r2 = true || Probe(true)
assert(r2 == true, "true || x must short-circuit to true")
assert(hits == 0, "RHS of || must not evaluate when LHS is true, hits=" + str(hits))

r3 = true && Probe(true)
assert(r3 == true, "true && Probe(true) evaluates RHS")
assert(hits == 1, "RHS of && must evaluate when LHS is true, hits=" + str(hits))

r4 = false || Probe(false)
assert(r4 == false, "false || Probe(false) evaluates RHS")
assert(hits == 2, "RHS of || must evaluate when LHS is false, hits=" + str(hits))

# operand-vs-bool result semantics (unspecified in SPEC, pinned as observed)
assert(type(6 && 4).name == "int", "evaluated && yields the RHS operand, got " + type(6 && 4).name)
assert((6 && 4) == 4, "6 && 4 == 4")
assert((0 && 9) == false, "0 && 9 short-circuits to false")
assert(type(6 || 4).name == "bool", "short-circuited || yields a bool literal")
assert((5 || "x") == true, "5 || x short-circuits to true")
assert(("" || 0) == 0, "empty string is falsy so || evaluates and yields 0")

# precedence: && before ||
assert((true && false || true) == true, "&& binds tighter than ||")
assert((false || true && false) == false, "&& binds tighter than || (2)")

<: "PASS: short-circuit effects"
