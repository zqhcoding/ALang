# Test: Bug 4 — bare-name assignment to class attr inside method body
# does NOT reliably modify the class attribute.
#
# Confirmed patterns:
# 1. `attr = this.attr + expr` — creates local var, class attr unchanged
# 2. `attr = expr` then `return attr` — compile error "used before initialization"
# 3. `attr = expr` at top-level of method — WORKS for simple assignments
# 4. Two-step assignment (intermediate local var) — WORKS as workaround
#
# Workaround: use `this.attrName` for all reads and writes of class
# attributes inside method bodies to avoid any Bug 4 variant.

class Bug4VariantB {
    counter = 0

    method BareRHSAssign(x) {
        counter = this.counter + x   # Creates local counter
        return this.counter           # this.counter still 0
    }

    method ThisRHSAssign(x) {
        this.counter = this.counter + x   # Correctly modifies class attr
        return this.counter
    }
}

class Bug4VariantC {
    val = 0

    method Workaround(v) {
        this.val = v      # WORKS: this. assign + this. read
        return this.val
    }
}

# Test Variant B: bare-name assign with this. RHS creates local
bb = Bug4VariantB()
r1 = bb.BareRHSAssign(5)
assert(r1 == 0, "BareRHSAssign should return 0 (this.counter unchanged), got " + str(r1))

r2 = bb.ThisRHSAssign(5)
assert(r2 == 5, "ThisRHSAssign should return 5, got " + str(r2))

# Test Variant C: workaround with this. reads and writes
bc = Bug4VariantC()
r3 = bc.Workaround(42)
assert(r3 == 42, "Workaround should return 42, got " + str(r3))

<: "PASS: Bug 4 (bare-name assign with this. RHS creates local) verified, workaround (this.) works"
