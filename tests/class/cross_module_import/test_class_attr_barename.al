# Test: bare-name assignment to class attr inside method body
# now correctly modifies the class attribute (fixed: MarkClassAttrRef
# in CompileAssign). Previously, bare-name assign created a local
# symbol without marking it as class-attr, causing subsequent reads
# to use LoadLocal instead of this.attr (Bug 4).

class BareTest {
    counter = 0

    method BareRHSAssign(x) {
        counter = counter + x
        return counter
    }

    method BareAssignAndRead(x) {
        counter = x
        return counter
    }
}

class ExplicitTest {
    val = 0

    method ExplicitAssign(v) {
        this.val = v
        return this.val
    }
}

# Test: bare-name assign + bare-name read correctly modifies this.counter
bb = BareTest()
r1 = bb.BareRHSAssign(5)
assert(r1 == 5, "BareRHSAssign(5) should be 5, got " + str(r1))

r2 = bb.BareRHSAssign(3)
assert(r2 == 8, "BareRHSAssign(3) after 5 should be 8, got " + str(r2))

r3 = bb.BareAssignAndRead(10)
assert(r3 == 10, "BareAssignAndRead(10) should be 10, got " + str(r3))

# Test: explicit this. still works
bc = ExplicitTest()
r4 = bc.ExplicitAssign(42)
assert(r4 == 42, "ExplicitAssign(42) should be 42, got " + str(r4))

<: "PASS: bare-name class attribute assignment fix verified"
