# Test: method and attribute with same name
# The attribute should keep its value, method should still be callable

function TestAttrPriority() {
    class C {
        val = 42
        function val() {
            return 5
        }
    }
    c = C()

    # Attribute access should return the attribute value (42), not the function slot
    r1 = c.val
    assert(r1 == 42, "attr with same name as method should keep its value")

    # Method call should still work via methodTable
    r2 = c.val()
    assert(r2 == 5, "method with same name as attr should be callable")
    <: "  PASS: attr keeps value, method callable\n"
}

function TestMultipleAttrMethods() {
    class C {
        x = 100
        y = 200
        function x() { return 1 }
        function y() { return 2 }
    }
    c = C()
    assert(c.x == 100, "attr x should keep value")
    assert(c.y == 200, "attr y should keep value")
    assert(c.x() == 1, "method x() should be callable")
    assert(c.y() == 2, "method y() should be callable")
    <: "  PASS: multiple attr-method same names\n"
}

TestAttrPriority()
TestMultipleAttrMethods()
<: "All method-attr collision tests passed\n"
